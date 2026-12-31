#include "IntermediateRepresentation/IrBuilder.hpp"
#include "IntermediateRepresentation/IrOpcode.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/RdnaMemoryOpDecoder.hpp"
#include "Translation/TranslationContext.hpp"
#include "Optimization/BindingAllocator.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "Optimization/SsaBuilder.hpp"
#include "Optimization/SrtWalker.hpp"
#include "Optimization/ResourceTracker.hpp"
#include "Optimization/ShaderInfoCollector.hpp"
#include "BdaAbi.hpp"
#include <spirv/unified1/spirv.hpp>
#include "SpirvBackend/SpirvEmitter.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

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

struct FormCase {
    RdnaOpcode op;
    std::uint32_t opcode;
    std::uint32_t dwords;
    bool ds;
};
const std::array<FormCase, 76u> Gfx1013Forms{{
    {RdnaOpcode::DsAddSrc2U64, 0xc0u, 2u, true},
    {RdnaOpcode::DsAndSrc2B64, 0xc9u, 2u, true},
    {RdnaOpcode::DsDecSrc2U64, 0xc4u, 2u, true},
    {RdnaOpcode::DsIncSrc2U64, 0xc3u, 2u, true},
    {RdnaOpcode::DsMaxSrc2F64, 0xd3u, 2u, true},
    {RdnaOpcode::DsMaxSrc2I64, 0xc6u, 2u, true},
    {RdnaOpcode::DsMaxSrc2U64, 0xc8u, 2u, true},
    {RdnaOpcode::DsMinSrc2F64, 0xd2u, 2u, true},
    {RdnaOpcode::DsMinSrc2I64, 0xc5u, 2u, true},
    {RdnaOpcode::DsMinSrc2U64, 0xc7u, 2u, true},
    {RdnaOpcode::DsOrSrc2B64, 0xcau, 2u, true},
    {RdnaOpcode::DsRsubSrc2U64, 0xc2u, 2u, true},
    {RdnaOpcode::DsSubSrc2U64, 0xc1u, 2u, true},
    {RdnaOpcode::DsWriteSrc2B64, 0xcdu, 2u, true},
    {RdnaOpcode::DsXorSrc2B64, 0xcbu, 2u, true},
    {RdnaOpcode::SAtomicAdd, 0x82u, 1u, false},
    {RdnaOpcode::SAtomicAddX2, 0xa2u, 2u, false},
    {RdnaOpcode::SAtomicAnd, 0x88u, 1u, false},
    {RdnaOpcode::SAtomicAndX2, 0xa8u, 2u, false},
    {RdnaOpcode::SAtomicCmpswap, 0x81u, 1u, false},
    {RdnaOpcode::SAtomicCmpswapX2, 0xa1u, 2u, false},
    {RdnaOpcode::SAtomicDec, 0x8cu, 1u, false},
    {RdnaOpcode::SAtomicDecX2, 0xacu, 2u, false},
    {RdnaOpcode::SAtomicInc, 0x8bu, 1u, false},
    {RdnaOpcode::SAtomicIncX2, 0xabu, 2u, false},
    {RdnaOpcode::SAtomicOr, 0x89u, 1u, false},
    {RdnaOpcode::SAtomicOrX2, 0xa9u, 2u, false},
    {RdnaOpcode::SAtomicSmax, 0x86u, 1u, false},
    {RdnaOpcode::SAtomicSmaxX2, 0xa6u, 2u, false},
    {RdnaOpcode::SAtomicSmin, 0x84u, 1u, false},
    {RdnaOpcode::SAtomicSminX2, 0xa4u, 2u, false},
    {RdnaOpcode::SAtomicSub, 0x83u, 1u, false},
    {RdnaOpcode::SAtomicSubX2, 0xa3u, 2u, false},
    {RdnaOpcode::SAtomicSwap, 0x80u, 1u, false},
    {RdnaOpcode::SAtomicSwapX2, 0xa0u, 2u, false},
    {RdnaOpcode::SAtomicUmax, 0x87u, 1u, false},
    {RdnaOpcode::SAtomicUmaxX2, 0xa7u, 2u, false},
    {RdnaOpcode::SAtomicUmin, 0x85u, 1u, false},
    {RdnaOpcode::SAtomicUminX2, 0xa5u, 2u, false},
    {RdnaOpcode::SAtomicXor, 0x8au, 1u, false},
    {RdnaOpcode::SAtomicXorX2, 0xaau, 2u, false},
    {RdnaOpcode::SBufferAtomicAdd, 0x42u, 1u, false},
    {RdnaOpcode::SBufferAtomicAddX2, 0x62u, 2u, false},
    {RdnaOpcode::SBufferAtomicAnd, 0x48u, 1u, false},
    {RdnaOpcode::SBufferAtomicAndX2, 0x68u, 2u, false},
    {RdnaOpcode::SBufferAtomicCmpswap, 0x41u, 1u, false},
    {RdnaOpcode::SBufferAtomicCmpswapX2, 0x61u, 2u, false},
    {RdnaOpcode::SBufferAtomicDec, 0x4cu, 1u, false},
    {RdnaOpcode::SBufferAtomicDecX2, 0x6cu, 2u, false},
    {RdnaOpcode::SBufferAtomicInc, 0x4bu, 1u, false},
    {RdnaOpcode::SBufferAtomicIncX2, 0x6bu, 2u, false},
    {RdnaOpcode::SBufferAtomicOr, 0x49u, 1u, false},
    {RdnaOpcode::SBufferAtomicOrX2, 0x69u, 2u, false},
    {RdnaOpcode::SBufferAtomicSmax, 0x46u, 1u, false},
    {RdnaOpcode::SBufferAtomicSmaxX2, 0x66u, 2u, false},
    {RdnaOpcode::SBufferAtomicSmin, 0x44u, 1u, false},
    {RdnaOpcode::SBufferAtomicSminX2, 0x64u, 2u, false},
    {RdnaOpcode::SBufferAtomicSub, 0x43u, 1u, false},
    {RdnaOpcode::SBufferAtomicSubX2, 0x63u, 2u, false},
    {RdnaOpcode::SBufferAtomicSwap, 0x40u, 1u, false},
    {RdnaOpcode::SBufferAtomicSwapX2, 0x60u, 2u, false},
    {RdnaOpcode::SBufferAtomicUmax, 0x47u, 1u, false},
    {RdnaOpcode::SBufferAtomicUmaxX2, 0x67u, 2u, false},
    {RdnaOpcode::SBufferAtomicUmin, 0x45u, 1u, false},
    {RdnaOpcode::SBufferAtomicUminX2, 0x65u, 2u, false},
    {RdnaOpcode::SBufferAtomicXor, 0x4au, 1u, false},
    {RdnaOpcode::SBufferAtomicXorX2, 0x6au, 2u, false},
    {RdnaOpcode::SBufferStoreDword, 0x18u, 1u, false},
    {RdnaOpcode::SBufferStoreDwordx2, 0x19u, 2u, false},
    {RdnaOpcode::SBufferStoreDwordx4, 0x1au, 4u, false},
    {RdnaOpcode::SScratchStoreDword, 0x15u, 1u, false},
    {RdnaOpcode::SScratchStoreDwordx2, 0x16u, 2u, false},
    {RdnaOpcode::SScratchStoreDwordx4, 0x17u, 4u, false},
    {RdnaOpcode::SStoreDword, 0x10u, 1u, false},
    {RdnaOpcode::SStoreDwordx2, 0x11u, 2u, false},
    {RdnaOpcode::SStoreDwordx4, 0x12u, 4u, false},
}};

void TestGfx1013OnlyFormsDecode() {
    for (const FormCase& form : Gfx1013Forms) {
        const std::uint32_t word0 = form.ds
            ? ((0x36u << 26u) | (form.opcode << 18u) | 2u)
            : ((0x3Du << 26u) | (form.opcode << 18u) | (3u << 6u) | 2u);
        const std::uint32_t word1 = form.ds ? ((4u << 24u) | (6u << 16u) | (5u << 8u) | 7u) : 0u;
        const std::array<std::uint32_t, 2> words = {word0, word1};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.op, form.op);
        EXPECT_EQ(inst.dataDwordCount, form.dwords);
        EXPECT_EQ(IsScalarMemoryOpcode(inst.op), !form.ds);
    }

    const std::array<std::uint32_t, 2> dsWords = {(0x36u << 26u) | (0xC0u << 18u) | 2u, (4u << 24u) | (6u << 16u) | (5u << 8u) | 7u};
    const RdnaInstruction ds = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(dsWords), 0u);
    EXPECT_EQ(ds.secondaryOffset, 8u);
    EXPECT_EQ(IsScalarMemoryOpcode(RdnaOpcode::SMovB32), false);
}

void TestGfx1013ScalarFormsDecodeOperands() {
    struct EncodedForm {
        RdnaOpcode op;
        std::uint32_t word0;
        bool glc;
    };
    constexpr std::uint32_t OffsetAndSoffset = 0x3c012344u;
    constexpr std::array<EncodedForm, 5> forms{{
        {RdnaOpcode::SStoreDword, 0xf4400504u, false},
        {RdnaOpcode::SBufferStoreDwordx4, 0xf4680504u, false},
        {RdnaOpcode::SAtomicSwap, 0xf6010504u, true},
        {RdnaOpcode::SAtomicDec, 0xf6310504u, true},
        {RdnaOpcode::SBufferAtomicCmpswapX2, 0xf5850504u, true},
    }};
    for (const auto& form : forms) {
        const std::array<std::uint32_t, 2> words{form.word0, OffsetAndSoffset};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.op, form.op);
        EXPECT_EQ(inst.glc, form.glc);
        EXPECT_EQ(inst.destination.reg, 20u);
        EXPECT_EQ(inst.source0.reg, 8u);
        EXPECT_EQ(inst.source1.reg, 30u);
        EXPECT_EQ(inst.memoryOffset, 0x12344u);
    }
}


void TestGfx1013OnlyFormsTranslate() {
    const std::array<std::uint32_t, 2> storeWords = {(0x3Du << 26u) | (0x10u << 18u) | (3u << 6u) | 2u, 0x40u};
    const RdnaInstruction store = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(storeWords), 0u);
    {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(store);
        bool foundStore = false;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::StoreAddressU32) foundStore = true;
        EXPECT_EQ(foundStore, true);
    }

    const std::array<std::uint32_t, 2> bufferStoreWords = {(0x3Du << 26u) | (0x18u << 18u) | (3u << 6u) | 2u, 0x40u};
    const RdnaInstruction bufferStore = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(bufferStoreWords), 0u);
    {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(bufferStore);
        bool foundStore = false;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::StoreBufferU32) foundStore = true;
        EXPECT_EQ(foundStore, true);
    }

    const auto smemWord = [](std::uint32_t opcode, std::uint32_t sdst, bool glc) {
        return (0x3Du << 26u) | (opcode << 18u) | (glc ? (1u << 16u) : 0u) | (sdst << 6u) | 1u;
    };
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x82u, 3u, false), 0x10u};
        const RdnaInstruction atomic = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(atomic);
        std::uint32_t written = 0u;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::SetScalarRegister) written++;
        EXPECT_EQ(written, 0u);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x82u, 3u, false), 0x10u};
        const RdnaInstruction atomic = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(atomic);
        const IrValue* emitted = nullptr;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::AddressAtomicIAdd32) emitted = value;
        EXPECT_EQ(emitted != nullptr, true);
        EXPECT_EQ(emitted->ArgumentCount(), 5u);
        const IrValue* active = emitted->Argument(4)->Resolve();
        EXPECT_EQ(active->Opcode(), IrOpcode::IEqual32);
        const IrValue* left = active->Argument(0)->Resolve();
        const IrValue* right = active->Argument(1)->Resolve();
        EXPECT_EQ(left->Opcode() == IrOpcode::LaneId || right->Opcode() == IrOpcode::LaneId, true);
        EXPECT_EQ(left->Opcode() == IrOpcode::ReadFirstLane || right->Opcode() == IrOpcode::ReadFirstLane, true);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x81u, 3u, true), 0x10u};
        const RdnaInstruction atomic = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(atomic);
        const IrValue* emitted = nullptr;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::AddressAtomicCmpSwap32) emitted = value;
        EXPECT_EQ(emitted != nullptr, true);
        EXPECT_EQ(emitted->ArgumentCount(), 6u);
        bool writtenBack = false;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::SetScalarRegister) {
                const IrValue* source = value->Argument(1)->Resolve();
                writtenBack = source->Opcode() == IrOpcode::ReadFirstLane && source->Argument(0)->Resolve() == emitted;
            }
        EXPECT_EQ(writtenBack, true);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0xa1u, 4u, true), 0x10u};
        const RdnaInstruction atomic = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(atomic);
        std::uint32_t written = 0u;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::SetScalarRegister) written++;
        EXPECT_EQ(written, 2u);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x8bu, 5u, false), 0x10u};
        const RdnaInstruction inc = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inc);
        const IrValue* atomic = nullptr;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::AddressAtomicInc32) atomic = value;
        EXPECT_EQ(atomic != nullptr, true);
        const IrValue* bound = atomic->Argument(3)->Resolve();
        EXPECT_EQ(bound->Opcode(), IrOpcode::GetScalarRegister);
        const GuestRegister source = bound->Argument(0)->Resolve()->Register();
        EXPECT_EQ(source.index, 5u);
        EXPECT_EQ(source.bank, RegisterBank::Scalar);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x15u, 3u, false), 0x10u};
        const RdnaInstruction store = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        program.Info().scratchDwords = 16u;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(store);
        bool foundResource = false;
        bool foundStore = false;
        bool laneAdjusted = false;
        for (const auto* value : block.Instructions()) {
            if (value->Opcode() == IrOpcode::GetScratchResource) foundResource = true;
            if (value->Opcode() == IrOpcode::StoreAddressU32) {
                foundStore = true;
                laneAdjusted = value->Argument(1)->Resolve()->Opcode() == IrOpcode::ISub32;
            }
        }
        EXPECT_EQ(foundResource, true);
        EXPECT_EQ(foundStore, true);
        EXPECT_EQ(laneAdjusted, true);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x17u, 4u, false), 0x10u};
        const RdnaInstruction store = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        program.Info().scratchDwords = 16u;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(store);
        std::uint32_t stores = 0u;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::StoreAddressU32) stores++;
        EXPECT_EQ(stores, 4u);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x12u, 104u, false), 0x10u};
        const RdnaInstruction store = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(store);
        const IrValue* composite = nullptr;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::CompositeConstructU32x4) composite = value;
        EXPECT_EQ(composite != nullptr, true);
        EXPECT_EQ(composite->Argument(2)->Resolve()->Opcode(), IrOpcode::GetVccLo);
        EXPECT_EQ(composite->Argument(3)->Resolve()->Opcode(), IrOpcode::GetVccHi);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x05u, 3u, false), 0x10u};
        const RdnaInstruction load = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        program.Info().scratchDwords = 16u;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(load);
        bool foundLoad = false;
        bool foundFirstLane = false;
        for (const auto* value : block.Instructions()) {
            if (value->Opcode() == IrOpcode::LoadAddressU32) foundLoad = true;
            if (value->Opcode() == IrOpcode::ReadFirstLane) foundFirstLane = true;
        }
        EXPECT_EQ(foundLoad, true);
        EXPECT_EQ(foundFirstLane, true);
    }
    {
        const std::array<std::uint32_t, 2> words = {smemWord(0x62u, 4u, false), 0x8u};
        const RdnaInstruction atomic = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(atomic);
        const IrValue* emitted = nullptr;
        for (const auto* value : block.Instructions())
            if (value->Opcode() == IrOpcode::BufferAtomicIAdd64) emitted = value;
        EXPECT_EQ(emitted != nullptr, true);
        EXPECT_EQ(emitted->ArgumentCount(), 6u);
        EXPECT_EQ(IrOpcodeType(emitted->Opcode()), IrType::U64);
    }
    const std::array<std::uint32_t, 2> src2Words = {(0x36u << 26u) | (0xC0u << 18u) | 2u, (4u << 24u) | (6u << 16u) | (5u << 8u) | 7u};
    const RdnaInstruction src2 = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(src2Words), 0u);
    {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(src2);
        bool foundLoad = false;
        bool foundAtomic = false;
        for (const auto* value : block.Instructions()) {
            if (value->Opcode() == IrOpcode::LoadSharedU32x2) foundLoad = true;
            if (value->Opcode() == IrOpcode::SharedAtomicIAdd64) foundAtomic = true;
        }
        EXPECT_EQ(foundLoad, true);
        EXPECT_EQ(foundAtomic, true);
    }
    {
        const std::array<std::uint32_t, 2> oddWords = {(0x36u << 26u) | (0xC0u << 18u) | 1u, (4u << 24u) | (6u << 16u) | (5u << 8u) | 7u};
        const RdnaInstruction odd = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(oddWords), 0u);
        EXPECT_EQ(odd.secondaryOffset, 4u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(odd);
        bool masked = false;
        for (const auto* value : block.Instructions()) {
            if (value->Opcode() != IrOpcode::LoadSharedU32x2) continue;
            const IrValue* sourceAddress = value->Argument(0)->Resolve();
            masked = sourceAddress->Opcode() == IrOpcode::BitwiseAnd32 && sourceAddress->Argument(1)->Resolve()->ImmediateU32() == 0xfffffff8u;
        }
        EXPECT_EQ(masked, true);
    }
}


std::vector<std::uint32_t> EmitCompute(const RdnaInstruction& inst) {
    IrProgram program;
    program.SetWaveSize(64);
    program.Resources().stage = IrShaderStage::Compute;
    program.Info().scratchDwords = 16u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    BlockInfo info;
    info.id = block.Id();
    program.Metadata().blockInfo.push_back(info);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(inst);
    SsaBuilder{}.Rewrite(program);
    SrtWalker{}.BuildPlan(program);
    ResourceTracker{}.Track(program);
    ShaderComputeInputInfo compute;
    compute.threadsNum[0] = 64u;
    compute.threadsNum[1] = 1u;
    compute.threadsNum[2] = 1u;
    compute.scratchSizeDwords = 16u;
    ShaderStageInputInfo inputs;
    inputs.compute = &compute;
    ShaderInfoCollector{}.Collect(program, inputs);
    const auto bindings = BindingAllocator{}.Allocate(program, BindingLayout{});
    static constexpr std::array<std::uint32_t, 7> capabilities{spv::CapabilityShader, spv::CapabilityImageGatherExtended, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityClipDistance, spv::CapabilityInt64Atomics};
    static constexpr std::array<std::string_view, 2> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage"};
    SpirvTargetOptions target{};
    target.vulkanVersion = 0x00401000u;
    target.spirvVersion = 0x00010300u;
    target.subgroupSize = 64u;
    target.bdaAbiVersion = BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    return SpirvEmitter().Emit(program, inputs, bindings, target);
}

std::uint32_t EntryFunctionId(const std::vector<std::uint32_t>& spirv) {
    std::size_t index = 5u;
    while (index < spirv.size()) {
        const auto count = spirv[index] >> 16u;
        const auto opcode = spirv[index] & 0xffffu;
        if (count == 0u) return 0u;
        if (opcode == spv::OpEntryPoint) return spirv[index + 2u];
        index += count;
    }
    return 0u;
}

std::vector<std::uint32_t> EntryOpcodes(const std::vector<std::uint32_t>& spirv) {
    const auto entry = EntryFunctionId(spirv);
    std::vector<std::uint32_t> opcodes;
    std::size_t index = 5u;
    bool inside = false;
    while (index < spirv.size()) {
        const auto count = spirv[index] >> 16u;
        const auto opcode = spirv[index] & 0xffffu;
        if (count == 0u) break;
        if (opcode == spv::OpFunction && spirv[index + 2u] == entry) inside = true;
        if (inside) opcodes.push_back(opcode);
        if (opcode == spv::OpFunctionEnd) inside = false;
        index += count;
    }
    return opcodes;
}

std::size_t CountOpcode(const std::vector<std::uint32_t>& opcodes, std::uint32_t opcode) {
    std::size_t count = 0u;
    for (const auto value : opcodes) count += value == opcode ? 1u : 0u;
    return count;
}

std::size_t BdaStoreCalls(const std::vector<std::uint32_t>& spirv) {
    const std::string_view prefix = "write_bda_bytes";
    std::vector<std::uint32_t> helpers;
    std::size_t calls = 0u;
    for (std::size_t index = 5u; index < spirv.size() && (spirv[index] >> 16u) != 0u; index += spirv[index] >> 16u) {
        const auto opcode = spirv[index] & 0xffffu;
        if (opcode == spv::OpName && std::string_view(reinterpret_cast<const char*>(&spirv[index + 2u])).starts_with(prefix)) helpers.push_back(spirv[index + 1u]);
        if (opcode == spv::OpFunctionCall) calls += static_cast<std::size_t>(std::count(helpers.begin(), helpers.end(), spirv[index + 3u]));
    }
    return calls;
}

void TestGfx1013FormsEmit() {
    const auto smem = [](std::uint32_t opcode, std::uint32_t sdst, std::uint32_t sbase) {
        return (0x3Du << 26u) | (opcode << 18u) | (sdst << 6u) | sbase;
    };
    struct EmitCase {
        const char* name;
        std::array<std::uint32_t, 2> words;
        std::uint32_t opcode;
        std::size_t minimum;
        std::size_t maximum;
    };
    const std::array<EmitCase, 17> cases{{
        {"S_ATOMIC_ADD", {smem(0x82u, 3u, 1u), 0x10u}, spv::OpAtomicIAdd, 1u, 1u},
        {"S_ATOMIC_CMPSWAP", {smem(0x81u, 3u, 1u), 0x10u}, spv::OpAtomicCompareExchange, 1u, 1u},
        {"S_ATOMIC_ADD_X2", {smem(0xa2u, 4u, 1u), 0x10u}, spv::OpAtomicIAdd, 1u, 1u},
        {"S_ATOMIC_CMPSWAP_X2", {smem(0xa1u, 4u, 1u), 0x10u}, spv::OpAtomicCompareExchange, 1u, 1u},
        {"S_ATOMIC_INC_X2", {smem(0xabu, 4u, 1u), 0x10u}, spv::OpAtomicCompareExchange, 1u, 0u},
        {"S_STORE_DWORD", {smem(0x10u, 3u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
        {"S_STORE_DWORDX4", {smem(0x12u, 4u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
        {"S_BUFFER_STORE_DWORD", {smem(0x18u, 2u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
        {"S_BUFFER_STORE_DWORDX2", {smem(0x19u, 2u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
        {"S_BUFFER_ATOMIC_ADD", {smem(0x42u, 2u, 1u), 0x10u}, spv::OpAtomicIAdd, 1u, 1u},
        {"S_BUFFER_ATOMIC_ADD_X2", {smem(0x62u, 4u, 1u), 0x10u}, spv::OpAtomicIAdd, 1u, 1u},
        {"S_BUFFER_ATOMIC_CMPSWAP_X2", {smem(0x61u, 4u, 1u), 0x10u}, spv::OpAtomicCompareExchange, 1u, 1u},
        {"S_BUFFER_ATOMIC_ADD with GLC", {smem(0x42u, 2u, 1u) | (1u << 16u), 0x10u}, spv::OpAtomicIAdd, 1u, 1u},
        {"DS_ADD_SRC2_U64", {(0x36u << 26u) | (0xC0u << 18u) | 2u, (4u << 24u) | (6u << 16u) | (5u << 8u) | 7u}, spv::OpAtomicCompareExchange, 1u, 0u},
        {"S_SCRATCH_LOAD_DWORD", {smem(0x05u, 3u, 1u), 0x10u}, spv::OpLoad, 1u, 0u},
        {"S_SCRATCH_STORE_DWORD", {smem(0x15u, 3u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
        {"S_SCRATCH_STORE_DWORDX4", {smem(0x17u, 4u, 1u), 0x10u}, spv::OpStore, 1u, 0u},
    }};
    for (const auto& test : cases) {
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(test.words), 0u);
        try {
            const auto spirv = EmitCompute(inst);
            if (spirv.empty()) {
                std::fprintf(stderr, "EmitCompute produced no words for %s\n", test.name);
                std::abort();
            }
            const auto opcodes = EntryOpcodes(spirv);
            const auto found = CountOpcode(opcodes, test.opcode) + (test.opcode == spv::OpStore ? BdaStoreCalls(spirv) : 0u);
            if (found < test.minimum || (test.maximum != 0u && found > test.maximum)) {
                std::fprintf(stderr, "%s emits %zu of opcode %u in the entry function\n", test.name, found, test.opcode);
                std::abort();
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "EmitCompute threw for %s: %s\n", test.name, error.what());
            std::abort();
        }
    }
}

void TestGfx1013FormsAllEmit() {
    for (const auto& form : Gfx1013Forms) {
        const std::array<std::uint32_t, 2> words = form.ds
            ? std::array<std::uint32_t, 2>{(0x36u << 26u) | (form.opcode << 18u) | 2u, (4u << 24u) | (6u << 16u) | (5u << 8u) | 7u}
            : std::array<std::uint32_t, 2>{(0x3Du << 26u) | (form.opcode << 18u) | (4u << 6u) | 1u, 0x10u};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        try {
            const auto spirv = EmitCompute(inst);
            if (spirv.empty()) {
                std::fprintf(stderr, "form 0x%x emitted no words\n", form.opcode);
                std::abort();
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "form 0x%x (opcode %u) threw: %s\n", form.opcode, static_cast<unsigned>(form.op), error.what());
            std::abort();
        }
    }
}

int main() {
    TestScalarLoadCacheFlags();
    TestDsWriteAddtidTolerance();
    TestDsReadAddtidTolerance();
    Test64BitScalarDescriptorVccLoAndRefusals();
    TestDsSrc2AddressOffsetDecodeAndTranslate();
    TestGfx1013OnlyFormsDecode();
    TestGfx1013ScalarFormsDecodeOperands();
    TestGfx1013OnlyFormsTranslate();
    TestGfx1013FormsEmit();
    TestGfx1013FormsAllEmit();
    return 0;
}
