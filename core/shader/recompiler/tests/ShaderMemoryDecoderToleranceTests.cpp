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

void TestGfx1013MemoryEncodings() {
    struct Fixture {
        std::uint32_t word0;
        std::uint32_t word1;
        RdnaOpcode opcode;
        std::uint32_t dataDwords;
    };
    constexpr std::array<Fixture, 61> fixtures{{
        {0xf6090104u, 0x061ffffcu, RdnaOpcode::SAtomicAdd, 1u},
        {0xf6890104u, 0x061ffffcu, RdnaOpcode::SAtomicAddX2, 2u},
        {0xf6210104u, 0x061ffffcu, RdnaOpcode::SAtomicAnd, 1u},
        {0xf6a10104u, 0x061ffffcu, RdnaOpcode::SAtomicAndX2, 2u},
        {0xf6050104u, 0x061ffffcu, RdnaOpcode::SAtomicCmpswap, 2u},
        {0xf6850104u, 0x061ffffcu, RdnaOpcode::SAtomicCmpswapX2, 4u},
        {0xf6310104u, 0x061ffffcu, RdnaOpcode::SAtomicDec, 1u},
        {0xf6b10104u, 0x061ffffcu, RdnaOpcode::SAtomicDecX2, 2u},
        {0xf62d0104u, 0x061ffffcu, RdnaOpcode::SAtomicInc, 1u},
        {0xf6ad0104u, 0x061ffffcu, RdnaOpcode::SAtomicIncX2, 2u},
        {0xf6250104u, 0x061ffffcu, RdnaOpcode::SAtomicOr, 1u},
        {0xf6a50104u, 0x061ffffcu, RdnaOpcode::SAtomicOrX2, 2u},
        {0xf6190104u, 0x061ffffcu, RdnaOpcode::SAtomicSmax, 1u},
        {0xf6990104u, 0x061ffffcu, RdnaOpcode::SAtomicSmaxX2, 2u},
        {0xf6110104u, 0x061ffffcu, RdnaOpcode::SAtomicSmin, 1u},
        {0xf6910104u, 0x061ffffcu, RdnaOpcode::SAtomicSminX2, 2u},
        {0xf60d0104u, 0x061ffffcu, RdnaOpcode::SAtomicSub, 1u},
        {0xf68d0104u, 0x061ffffcu, RdnaOpcode::SAtomicSubX2, 2u},
        {0xf6010104u, 0x061ffffcu, RdnaOpcode::SAtomicSwap, 1u},
        {0xf6810104u, 0x061ffffcu, RdnaOpcode::SAtomicSwapX2, 2u},
        {0xf61d0104u, 0x061ffffcu, RdnaOpcode::SAtomicUmax, 1u},
        {0xf69d0104u, 0x061ffffcu, RdnaOpcode::SAtomicUmaxX2, 2u},
        {0xf6150104u, 0x061ffffcu, RdnaOpcode::SAtomicUmin, 1u},
        {0xf6950104u, 0x061ffffcu, RdnaOpcode::SAtomicUminX2, 2u},
        {0xf6290104u, 0x061ffffcu, RdnaOpcode::SAtomicXor, 1u},
        {0xf6a90104u, 0x061ffffcu, RdnaOpcode::SAtomicXorX2, 2u},
        {0xf5090104u, 0x06000018u, RdnaOpcode::SBufferAtomicAdd, 1u},
        {0xf5890104u, 0x06000018u, RdnaOpcode::SBufferAtomicAddX2, 2u},
        {0xf5210104u, 0x06000018u, RdnaOpcode::SBufferAtomicAnd, 1u},
        {0xf5a10104u, 0x06000018u, RdnaOpcode::SBufferAtomicAndX2, 2u},
        {0xf5050104u, 0x06000018u, RdnaOpcode::SBufferAtomicCmpswap, 2u},
        {0xf5850104u, 0x06000018u, RdnaOpcode::SBufferAtomicCmpswapX2, 4u},
        {0xf5310104u, 0x06000018u, RdnaOpcode::SBufferAtomicDec, 1u},
        {0xf5b10104u, 0x06000018u, RdnaOpcode::SBufferAtomicDecX2, 2u},
        {0xf52d0104u, 0x06000018u, RdnaOpcode::SBufferAtomicInc, 1u},
        {0xf5ad0104u, 0x06000018u, RdnaOpcode::SBufferAtomicIncX2, 2u},
        {0xf5250104u, 0x06000018u, RdnaOpcode::SBufferAtomicOr, 1u},
        {0xf5a50104u, 0x06000018u, RdnaOpcode::SBufferAtomicOrX2, 2u},
        {0xf5190104u, 0x06000018u, RdnaOpcode::SBufferAtomicSmax, 1u},
        {0xf5990104u, 0x06000018u, RdnaOpcode::SBufferAtomicSmaxX2, 2u},
        {0xf5110104u, 0x06000018u, RdnaOpcode::SBufferAtomicSmin, 1u},
        {0xf5910104u, 0x06000018u, RdnaOpcode::SBufferAtomicSminX2, 2u},
        {0xf50d0104u, 0x06000018u, RdnaOpcode::SBufferAtomicSub, 1u},
        {0xf58d0104u, 0x06000018u, RdnaOpcode::SBufferAtomicSubX2, 2u},
        {0xf5010104u, 0x06000018u, RdnaOpcode::SBufferAtomicSwap, 1u},
        {0xf5810104u, 0x06000018u, RdnaOpcode::SBufferAtomicSwapX2, 2u},
        {0xf51d0104u, 0x06000018u, RdnaOpcode::SBufferAtomicUmax, 1u},
        {0xf59d0104u, 0x06000018u, RdnaOpcode::SBufferAtomicUmaxX2, 2u},
        {0xf5150104u, 0x06000018u, RdnaOpcode::SBufferAtomicUmin, 1u},
        {0xf5950104u, 0x06000018u, RdnaOpcode::SBufferAtomicUminX2, 2u},
        {0xf5290104u, 0x06000018u, RdnaOpcode::SBufferAtomicXor, 1u},
        {0xf5a90104u, 0x06000018u, RdnaOpcode::SBufferAtomicXorX2, 2u},
        {0xf4610104u, 0x06000018u, RdnaOpcode::SBufferStoreDword, 1u},
        {0xf4650104u, 0x06000018u, RdnaOpcode::SBufferStoreDwordx2, 2u},
        {0xf4690104u, 0x06000018u, RdnaOpcode::SBufferStoreDwordx4, 4u},
        {0xf4540104u, 0x061ffffcu, RdnaOpcode::SScratchStoreDword, 1u},
        {0xf4580104u, 0x061ffffcu, RdnaOpcode::SScratchStoreDwordx2, 2u},
        {0xf45c0104u, 0x061ffffcu, RdnaOpcode::SScratchStoreDwordx4, 4u},
        {0xf4410104u, 0x061ffffcu, RdnaOpcode::SStoreDword, 1u},
        {0xf4450104u, 0x061ffffcu, RdnaOpcode::SStoreDwordx2, 2u},
        {0xf4490104u, 0x061ffffcu, RdnaOpcode::SStoreDwordx4, 4u},
    }};
    for (const auto& fixture : fixtures) {
        const std::array words{fixture.word0, fixture.word1, 0xbf810000u};
        const auto inst = DecodeRdnaInstruction(0u, words, 0u);
        EXPECT_EQ(inst.op, fixture.opcode);
        EXPECT_EQ(inst.wordCount, 2u);
        EXPECT_EQ(inst.rawWords[0], words[0]);
        EXPECT_EQ(inst.rawWords[1], words[1]);
        EXPECT_EQ(inst.dataDwordCount, fixture.dataDwords);
        EXPECT_EQ(DecodeRdnaInstruction(8u, words, 2u).wordCount, 1u);
        EXPECT_EQ(inst.family, RdnaInstructionFamily::SMEM);
        EXPECT_EQ(IsScalarMemoryOpcode(inst.op), true);
        EXPECT_EQ(inst.sourceCount, 2u);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.source0.reg, 8u);
        EXPECT_EQ(inst.source1.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.source1.reg, 3u);
        EXPECT_EQ(inst.destination.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.destination.reg, 4u);
        EXPECT_EQ(inst.memoryOffset, fixture.word1 == 0x06000018u ? 24u : 0xfffffffcu);
        EXPECT_EQ(inst.glc, inst.op != RdnaOpcode::SScratchStoreDword &&
                            inst.op != RdnaOpcode::SScratchStoreDwordx2 &&
                            inst.op != RdnaOpcode::SScratchStoreDwordx4);
        EXPECT_EQ(inst.dlc, false);
    }

    const std::array boundary{0xf4401a75u, 0xd20ffffcu};
    const auto vccBase = DecodeRdnaInstruction(0u, boundary, 0u);
    EXPECT_EQ(vccBase.source0.kind, RdnaOperandKind::VccLo);
    EXPECT_EQ(vccBase.source1.reg, 105u);
    EXPECT_EQ(vccBase.destination.reg, 105u);
    EXPECT_EQ(vccBase.memoryOffset, 0xffffcu);

    const std::array dlc{0xf6084104u, 0x06000000u};
    const auto atomic = DecodeRdnaInstruction(0u, dlc, 0u);
    EXPECT_EQ(atomic.glc, false);
    EXPECT_EQ(atomic.dlc, true);

    ExpectThrows({0xf4440144u, 0xfa000000u}, "invalid SMEM data register tuple");
    ExpectThrows({0xf4481a04u, 0xfa000000u}, "invalid SMEM data register tuple");
    ExpectThrows({0xf4600105u, 0xfa000000u}, "invalid SMEM buffer descriptor register tuple");
    ExpectThrows({0xf4600134u, 0xfa000000u}, "invalid SMEM buffer descriptor register tuple");
    ExpectThrows({0xf4600104u, 0xfa100000u}, "SMEM buffer write requires an unsigned 20-bit immediate offset");
    ExpectThrows({0xf44c0104u, 0xfa000000u}, "SMEM opcode is not supported");
    ExpectThrows({0xdb500000u, 0x00000009u}, "DS opcode is not supported");

    for (const std::uint32_t word : {0xf4410104u}) {
        const std::array words{word};
        bool truncated = false;
        try {
            (void)DecodeRdnaMemoryOp(words, 0u);
        } catch (const std::out_of_range&) {
            truncated = true;
        }
        Require(truncated, "gfx1013 memory instruction must consume two words");
    }
}

void TestGfx1013ScalarWriteElection() {
    struct Fixture {
        std::array<std::uint32_t, 2> words;
        IrOpcode memoryWrite;
        std::uint32_t memoryWrites;
        std::uint32_t registerWrites;
    };
    constexpr std::array<Fixture, 8> fixtures{{
        {{0xf4410104u, 0x061ffffcu}, IrOpcode::StoreAddressU32, 1u, 0u},
        {{0xf4690104u, 0x06000018u}, IrOpcode::StoreBufferU32, 4u, 0u},
        {{0xf4481f44u, 0xfa000000u}, IrOpcode::StoreAddressU32, 4u, 0u},
        {{0xf6891f44u, 0xfa000000u}, IrOpcode::AddressAtomicIAdd64, 1u, 0u},
        {{0xf6840104u, 0xfa00000cu}, IrOpcode::AddressAtomicCmpSwap64, 1u, 0u},
        {{0xf6850104u, 0x061ffffcu}, IrOpcode::AddressAtomicCmpSwap64, 1u, 2u},
        {{0xf5890104u, 0x06000018u}, IrOpcode::BufferAtomicIAdd64, 1u, 2u},
        {{0xf5a00104u, 0xfa000000u}, IrOpcode::BufferAtomicAnd64, 1u, 0u},
    }};
    for (const auto& fixture : fixtures) {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(DecodeRdnaInstruction(0u, fixture.words, 0u));
        EXPECT_EQ(program.Metadata().scalarMemoryWrites, true);
        EXPECT_EQ(program.Metadata().scalarMemoryAtomics64, IrOpcodeType(fixture.memoryWrite) == IrType::U64);

        std::uint32_t memoryWrites = 0u;
        std::uint32_t registerWrites = 0u;
        std::uint32_t broadcasts = 0u;
        for (const auto* value : block.Instructions()) {
            if (value->Opcode() == IrOpcode::ReadFirstLane) ++broadcasts;
            if (value->Opcode() == IrOpcode::SetScalarRegister) ++registerWrites;
            if (value->Opcode() == fixture.memoryWrite) {
                ++memoryWrites;
                const auto* predicate = value->Arguments()[value->ArgumentCount() - 1u];
                Require(!predicate->HasImmediate(), "SMEM side effect must use a wave election");
            }
            EXPECT_EQ(value->Opcode() == IrOpcode::GetExec, false);
        }
        EXPECT_EQ(broadcasts, 1u + fixture.registerWrites);
        EXPECT_EQ(memoryWrites, fixture.memoryWrites);
        EXPECT_EQ(registerWrites, fixture.registerWrites);
    }
}

void TestGfx1013UnsupportedMemoryScopes() {
    struct Fixture {
        std::array<std::uint32_t, 2> words;
        const char* message;
    };
    constexpr std::array<Fixture, 1> fixtures{{
        {{0xf4540104u, 0x061ffffcu}, "s_scratch_store is unsupported: requires a verified scalar scratch layout"},
    }};
    for (const auto& fixture : fixtures) {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        bool rejected = false;
        try {
            context.TranslateInstruction(DecodeRdnaInstruction(0u, fixture.words, 0u));
        } catch (const std::runtime_error& error) {
            EXPECT_EQ(std::string_view(error.what()), std::string_view(fixture.message));
            rejected = true;
        }
        Require(rejected, "unsupported gfx1013 memory scopes must fail translation");
    }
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

}

int main() {
    TestGfx1013MemoryEncodings();
    TestGfx1013ScalarWriteElection();
    TestGfx1013UnsupportedMemoryScopes();
    TestScalarLoadCacheFlags();
    TestDsWriteAddtidTolerance();
    TestDsReadAddtidTolerance();
    Test64BitScalarDescriptorVccLoAndRefusals();
    return 0;
}
