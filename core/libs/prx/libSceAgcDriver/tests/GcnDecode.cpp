#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using namespace ShaderRecompiler;

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    ++failures;
}

RdnaInstruction Decode(std::span<const std::uint32_t> words) {
    return DecodeGcnInstruction(0u, words, 0u);
}

void SetregImmKeepsItsLiteral() {
    const std::array<std::uint32_t, 3> setreg{0xba80f801u, 0x12345678u, 0xbf810000u};
    const auto instruction = Decode(setreg);
    Check(instruction.op == RdnaOpcode::SSetregImm32B32, "s_setreg_imm32_b32 did not decode as its RDNA opcode");
    Check(instruction.wordCount == 2u, "a GCN s_setreg_imm32_b32 is not two words");
    Check(instruction.source0.value == 0x12345678u, "s_setreg_imm32_b32 lost its literal");
    const std::array<std::uint32_t, 2> movk{0xb0001234u, 0xbf810000u};
    Check(Decode(movk).wordCount == 1u, "s_movk_i32 took a literal word");
}

bool RefusedAs(std::span<const std::uint32_t> words, std::string_view encoding, long long opcode) {
    try {
        static_cast<void>(Decode(words));
    } catch (const UnsupportedInstructionError& error) {
        return error.encoding != nullptr && encoding == error.encoding && error.opcodeValue == opcode;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

void DppIsRefusedByName() {
    const std::array<std::uint32_t, 2> move{0x7e1002fau, 0xff011109u};
    Check(RefusedAs(move, "VOP1_DPP", 0x01), "DPP v_mov_b32 was not refused as VOP1_DPP");
    const std::array<std::uint32_t, 2> nop{0x7e0000fau, 0xff011100u};
    Check(RefusedAs(nop, "VOP1_DPP", 0x00), "DPP v_nop was not refused as VOP1_DPP");
    const std::array<std::uint32_t, 2> add{0x060a0cfau, 0xff011107u};
    Check(RefusedAs(add, "VOP2_DPP", 0x03), "DPP v_add_f32 was not refused as VOP2_DPP");
    const std::array<std::uint32_t, 2> carry{0x4a1416fau, 0xff011107u};
    Check(RefusedAs(carry, "VOP2_DPP", 0x25), "DPP v_add_i32, which AnyPS5 promotes to VOP3, was not refused as VOP2_DPP");
    const std::array<std::uint32_t, 2> compare{0x7c0206fau, 0xff011102u};
    Check(RefusedAs(compare, "VOPC_DPP", 0x01), "DPP v_cmp_lt_f32 was not refused as VOPC_DPP");
    const std::array<std::uint32_t, 2> integerCompare{0x7d0206fau, 0xff011102u};
    Check(RefusedAs(integerCompare, "VOPC_DPP", 0x81), "DPP v_cmp_lt_i32 was not refused as VOPC_DPP with its opcode");
    const std::array<std::uint32_t, 1> firstWordOnly{0x7c0206fau};
    Check(RefusedAs(firstWordOnly, "VOPC_DPP", 0x01), "a DPP instruction cut after its first word was not refused as VOPC_DPP");
    const std::array<std::uint32_t, 1> madmkFirstWord{0x400a0cfau};
    Check(RefusedAs(madmkFirstWord, "VOP2_DPP", 0x20), "DPP v_madmk_f32 cut before its constant was not refused as VOP2_DPP");
    const std::array<std::uint32_t, 1> highVgpr{0x7e1003fau};
    const auto fromV250 = Decode(highVgpr);
    Check(fromV250.op == RdnaOpcode::VMovB32 && fromV250.source0.kind == RdnaOperandKind::VectorRegister && fromV250.source0.reg == 250u, "v_mov_b32 from v250 was refused or decoded wrongly");
}

bool Throws(std::span<const std::uint32_t> words) {
    try {
        static_cast<void>(Decode(words));
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

bool ThrowsOutOfRange(std::span<const std::uint32_t> words) {
    try {
        static_cast<void>(Decode(words));
    } catch (const std::out_of_range&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

bool ThrowsMentioning(std::span<const std::uint32_t> words, const char* text) {
    try {
        static_cast<void>(Decode(words));
    } catch (const std::exception& error) {
        return std::string(error.what()).find(text) != std::string::npos;
    }
    return false;
}

constexpr std::uint32_t Mtbuf(std::uint32_t opcode, std::uint32_t dataFormat, std::uint32_t numberFormat, bool addr64) {
    return (0x3au << 26u) | (numberFormat << 23u) | (dataFormat << 19u) | (opcode << 16u) | (addr64 ? 1u << 15u : 0u) | (1u << 13u) | 0x10u;
}

constexpr std::uint32_t MtbufOperands = 2u | (6u << 8u) | (3u << 16u) | (0x80u << 24u);

void MtbufKeepsItsFormat() {
    constexpr std::uint32_t dataFormat = 14u;
    constexpr std::uint32_t numberFormat = 7u;
    const std::array<std::uint32_t, 2> store{Mtbuf(7u, dataFormat, numberFormat, false), MtbufOperands};
    const auto instruction = Decode(store);
    const auto unified = GcnBufferFormats()[(dataFormat << 3u) | numberFormat];
    Check(instruction.op == RdnaOpcode::TbufferStoreFormatXyzw, "tbuffer_store_format_xyzw did not decode as its RDNA opcode");
    Check(instruction.wordCount == 2u, "a GCN MTBUF is not two words");
    Check(unified != 0u && instruction.dataFormat == (unified & 0xfu) && instruction.numberFormat == (unified >> 4u), "MTBUF DFMT 32_32_32_32 with NFMT FLOAT did not become its unified RDNA format");
    Check(instruction.memoryOffset == 0x10u && instruction.idxen && !instruction.offen, "MTBUF offset or index flags changed");
    const std::array<std::uint32_t, 2> load{Mtbuf(0u, 4u, 4u, false), MtbufOperands};
    Check(Decode(load).op == RdnaOpcode::TbufferLoadFormatX, "tbuffer_load_format_x did not decode as its RDNA opcode");
    const std::array<std::uint32_t, 2> reserved{Mtbuf(0u, 4u, 4u, false), MtbufOperands | (1u << 21u)};
    Check(Decode(reserved).op == RdnaOpcode::TbufferLoadFormatX, "MTBUF word 1 bit 21, reserved on GCN, changed the RDNA opcode");
    const std::array<std::uint32_t, 2> addr64{Mtbuf(7u, dataFormat, numberFormat, true), MtbufOperands};
    Check(Throws(addr64), "an ADDR64 MTBUF was accepted");
    const std::array<std::uint32_t, 2> invalid{Mtbuf(7u, 0u, numberFormat, false), MtbufOperands};
    Check(Throws(invalid), "an MTBUF with DFMT INVALID was accepted");
}

constexpr std::uint32_t MubufAddr64(std::uint32_t opcode, std::uint32_t flags = 0u) {
    return (0x38u << 26u) | (opcode << 18u) | (1u << 15u) | flags | 0x10u;
}

void MubufAddr64Decodes() {
    const std::array<std::uint32_t, 2> load{MubufAddr64(0x0cu), MtbufOperands};
    const auto instruction = Decode(load);
    Check(instruction.op == RdnaOpcode::BufferLoadDword && instruction.addr64 && !instruction.dlc, "an ADDR64 buffer_load_dword did not decode as a 64-bit addressed buffer_load_dword");
    Check(instruction.wordCount == 2u && instruction.memoryOffset == 0x10u && instruction.source0.reg == 2u, "an ADDR64 buffer_load_dword lost its offset or address register");
    const std::array<std::uint32_t, 2> store{MubufAddr64(0x1cu), MtbufOperands};
    Check(Decode(store).op == RdnaOpcode::BufferStoreDword && Decode(store).addr64, "an ADDR64 buffer_store_dword did not decode as a 64-bit addressed buffer_store_dword");
    const std::array<std::uint32_t, 2> plain{MubufAddr64(0x0cu) & ~(1u << 15u), MtbufOperands};
    Check(!Decode(plain).addr64, "a buffer_load_dword without ADDR64 decoded as 64-bit addressed");
    for (const auto flag : {12u, 13u, 16u}) {
        const std::array<std::uint32_t, 2> mixed{MubufAddr64(0x0cu, 1u << flag), MtbufOperands};
        Check(RefusedAs(mixed, "MUBUF_ADDR64", 0x0c), "an ADDR64 buffer_load_dword with OFFEN, IDXEN or LDS was not refused as MUBUF_ADDR64");
    }
    const std::array<std::uint32_t, 2> tfe{MubufAddr64(0x0cu), MtbufOperands | (1u << 23u)};
    Check(RefusedAs(tfe, "MUBUF_ADDR64", 0x0c), "an ADDR64 buffer_load_dword with TFE was not refused as MUBUF_ADDR64");
}

void RsqClampIsTagged() {
    constexpr std::uint32_t source = 256u + 5u;
    const std::array<std::uint32_t, 1> vop1{(0x3fu << 25u) | (1u << 17u) | (0x2cu << 9u) | source};
    Check(Decode(vop1).op == RdnaOpcode::VRsqClampF32, "VOP1 v_rsq_clamp_f32 did not decode as VRsqClampF32");
    const std::array<std::uint32_t, 1> rsq{(0x3fu << 25u) | (1u << 17u) | (0x2eu << 9u) | source};
    Check(Decode(rsq).op == RdnaOpcode::VRsqF32, "VOP1 v_rsq_f32 changed its opcode");
    const std::array<std::uint32_t, 2> vop3{(0x34u << 26u) | (0x1acu << 17u) | 1u, source};
    Check(Decode(vop3).op == RdnaOpcode::VRsqClampF32, "VOP3 v_rsq_clamp_f32 did not decode as VRsqClampF32");
}

void LegacyAndClampVop1Decode() {
    struct Case {
        std::uint32_t opcode;
        RdnaOpcode expected;
        const char* name;
    };
    constexpr std::uint32_t source = 256u + 4u;
    for (const auto& test : {Case{0x30u, RdnaOpcode::VRcpClampF64, "v_rcp_clamp_f64"}, Case{0x32u, RdnaOpcode::VRsqClampF64, "v_rsq_clamp_f64"}, Case{0x45u, RdnaOpcode::VLogF32, "v_log_legacy_f32"}, Case{0x46u, RdnaOpcode::VExpF32, "v_exp_legacy_f32"}}) {
        const std::array<std::uint32_t, 1> vop1{(0x3fu << 25u) | (2u << 17u) | (test.opcode << 9u) | source};
        const auto short32 = Decode(vop1);
        Check(short32.op == test.expected && short32.wordCount == 1u, (std::string("VOP1 ") + test.name + " did not decode as its opcode").c_str());
        Check(short32.destination.reg == 2u && short32.source0.reg == 4u, (std::string("VOP1 ") + test.name + " lost a register").c_str());
        const std::array<std::uint32_t, 2> vop3{(0x34u << 26u) | ((0x180u + test.opcode) << 17u) | (1u << 8u) | 2u, source | (1u << 29u)};
        const auto long64 = Decode(vop3);
        Check(long64.op == test.expected && long64.wordCount == 2u, (std::string("VOP3 ") + test.name + " did not decode as its opcode").c_str());
        Check(long64.source0.absolute && long64.source0.negate, (std::string("VOP3 ") + test.name + " lost its source modifiers").c_str());
    }
}

void PkaccumReadsItsDestination() {
    const auto packs = [](const RdnaInstruction& instruction, std::uint32_t wordCount) {
        return instruction.op == RdnaOpcode::VCvtPkU8F32 && instruction.wordCount == wordCount && instruction.destination.kind == RdnaOperandKind::VectorRegister && instruction.destination.reg == 2u &&
            instruction.source1.kind == RdnaOperandKind::VectorRegister && instruction.source1.reg == 7u && instruction.source2.kind == RdnaOperandKind::VectorRegister && instruction.source2.reg == 2u;
    };
    constexpr std::uint32_t vop2 = (0x2cu << 25u) | (2u << 17u) | (7u << 9u);
    const std::array<std::uint32_t, 1> plain{vop2 | (256u + 5u)};
    Check(packs(Decode(plain), 1u), "VOP2 v_cvt_pkaccum_u8_f32 did not decode as v_cvt_pk_u8_f32 with its destination as the third source");
    const std::array<std::uint32_t, 2> literal{vop2 | 0xffu, 0x40400000u};
    const auto withLiteral = Decode(literal);
    Check(packs(withLiteral, 2u) && withLiteral.source0.value == 0x40400000u, "VOP2 v_cvt_pkaccum_u8_f32 lost its literal");
    const std::array<std::uint32_t, 2> vop3{(0x34u << 26u) | (0x12cu << 17u) | (1u << 8u) | 2u, (256u + 5u) | ((256u + 7u) << 9u) | ((256u + 9u) << 18u) | (1u << 29u)};
    const auto modified = Decode(vop3);
    Check(packs(modified, 2u), "VOP3 v_cvt_pkaccum_u8_f32 took its unused third source field as an operand");
    Check(modified.source0.absolute && modified.source0.negate, "VOP3 v_cvt_pkaccum_u8_f32 lost its source modifiers");
}

void SopkComparesAndAdd() {
    constexpr std::uint32_t immediate = 0x1234u;
    const auto sopk = [](std::uint32_t opcode) { return (0xbu << 28u) | (opcode << 23u) | (5u << 16u) | immediate; };
    const std::array<std::uint32_t, 1> addk{sopk(0x0fu)};
    Check(Decode(addk).op == RdnaOpcode::SAddI32, "s_addk_i32 did not decode as its RDNA opcode");
    const std::array<std::uint32_t, 1> cmpkEq{sopk(0x03u)};
    Check(Decode(cmpkEq).op == RdnaOpcode::SCmpEqI32, "s_cmpk_eq_i32 did not decode as its RDNA opcode");
    const std::array<std::uint32_t, 1> cmpkLe{sopk(0x0eu)};
    Check(Decode(cmpkLe).op == RdnaOpcode::SCmpLeU32, "s_cmpk_le_u32 did not decode as its RDNA opcode");
}

constexpr std::uint32_t Smrd(std::uint32_t opcode, bool immediate, std::uint32_t offset) {
    return (0x18u << 27u) | (opcode << 22u) | (8u << 15u) | (2u << 9u) | (immediate ? 1u << 8u : 0u) | offset;
}

void SmrdLiteralOffset() {
    const std::array<std::uint32_t, 2> literal{Smrd(10u, false, 0xffu), 0x40u};
    const auto instruction = Decode(literal);
    Check(instruction.op == RdnaOpcode::SBufferLoadDwordx4, "s_buffer_load_dwordx4 with a literal offset did not decode as its RDNA opcode");
    Check(instruction.wordCount == 2u, "a GCN SMRD with a literal offset is not two words");
    Check(instruction.memoryOffset == 0x100, "an SMRD literal offset is not counted in dwords");
    Check(instruction.source1.kind == RdnaOperandKind::Null, "an SMRD literal offset added an SGPR offset");
    const std::array<std::uint32_t, 1> immediate{Smrd(10u, true, 0x10u)};
    const auto immediateInstruction = Decode(immediate);
    Check(immediateInstruction.wordCount == 1u && immediateInstruction.memoryOffset == 0x40, "an SMRD immediate offset changed");
    const std::array<std::uint32_t, 2> largest{Smrd(10u, false, 0xffu), 0x3ffffu};
    Check(Decode(largest).memoryOffset == 0xffffc, "the largest SMRD literal offset RDNA encodes was refused");
    const std::array<std::uint32_t, 2> beyond{Smrd(10u, false, 0xffu), 0x40000u};
    Check(Throws(beyond), "an SMRD literal offset past the RDNA offset range was accepted");
    const std::array<std::uint32_t, 1> truncated{Smrd(10u, false, 0xffu)};
    Check(Throws(truncated), "an SMRD literal offset past the end of the code was accepted");
}

void RefusalsKeepAReportName() {
    const std::array<std::uint32_t, 1> reservedVop1{(0x3fu << 25u) | (1u << 17u) | (0x47u << 9u) | (256u + 5u)};
    Check(RefusedAs(reservedVop1, "VOP3_PROMOTED", 0x1c7), "VOP1 opcode 0x47, which Sea Islands does not define, was not refused as VOP3_PROMOTED");
    const std::array<std::uint32_t, 1> reservedVop2{(0x3cu << 25u) | (1u << 17u) | (2u << 9u) | (256u + 5u)};
    Check(RefusedAs(reservedVop2, "VOP3_PROMOTED", 0x13c), "VOP2 opcode 0x3c, which Sea Islands does not define, was not refused as VOP3_PROMOTED");
    const std::array<std::uint32_t, 2> mubufAddr64{(0x38u << 26u) | (0x03u << 18u) | (1u << 15u), MtbufOperands};
    Check(RefusedAs(mubufAddr64, "MUBUF_ADDR64", 0x03), "an ADDR64 buffer_load_format_xyzw was not refused as MUBUF_ADDR64");
    const std::array<std::uint32_t, 2> mtbufAddr64{Mtbuf(7u, 14u, 7u, true), MtbufOperands};
    Check(RefusedAs(mtbufAddr64, "MTBUF_ADDR64", 7), "an ADDR64 tbuffer_store_format_xyzw was not refused as MTBUF_ADDR64");
    const std::array<std::uint32_t, 2> mtbufInvalid{Mtbuf(7u, 0u, 7u, false), MtbufOperands};
    Check(RefusedAs(mtbufInvalid, "MTBUF_FORMAT", 7), "an MTBUF with DFMT INVALID was not refused as MTBUF_FORMAT");
    const std::array<std::uint32_t, 2> smrdBeyond{Smrd(10u, false, 0xffu), 0x40000u};
    Check(RefusedAs(smrdBeyond, "SMRD_LITERAL_OFFSET", 10), "an SMRD literal offset past the RDNA offset range was not refused as SMRD_LITERAL_OFFSET");
}

void Vop3FormsOfMappedVop2AndVopcDecode() {
    const std::array<std::uint32_t, 3> subb{0xd2520401u, 0x001a0702u, 0xbf810000u};
    const auto borrow = Decode(subb);
    Check(borrow.op == RdnaOpcode::VSubCoCiU32, "VOP3 v_subb_u32 did not decode as v_sub_co_ci_u32");
    Check(borrow.wordCount == 2u, "VOP3 v_subb_u32 is not two words");
    Check(borrow.destination.kind == RdnaOperandKind::VectorRegister && borrow.destination.reg == 1u, "VOP3 v_subb_u32 lost its vector destination");
    Check(borrow.destination2.kind == RdnaOperandKind::ScalarRegister && borrow.destination2.reg == 4u, "VOP3 v_subb_u32 lost its borrow-out SGPR pair");
    Check(borrow.source2.kind == RdnaOperandKind::ScalarRegister && borrow.source2.reg == 6u, "VOP3 v_subb_u32 lost its borrow-in SGPR pair");
    const std::array<std::uint32_t, 3> subbrev{0xd2540401u, 0x001a0702u, 0xbf810000u};
    Check(Decode(subbrev).op == RdnaOpcode::VSubrevCoCiU32, "VOP3 v_subbrev_u32 did not decode as v_subrev_co_ci_u32");
    const std::array<std::uint32_t, 3> truF32{0xd01e0004u, 0x00020300u, 0xbf810000u};
    const auto always = Decode(truF32);
    Check(always.op == RdnaOpcode::VCmpTruF32, "VOP3 v_cmp_tru_f32 did not decode as its RDNA opcode");
    Check(always.destination.kind == RdnaOperandKind::ScalarRegister && always.destination.reg == 4u, "VOP3 v_cmp_tru_f32 lost its scalar destination");
    const std::array<std::uint32_t, 3> cmpsLtF32{0xd0820004u, 0x00020300u, 0xbf810000u};
    Check(Decode(cmpsLtF32).op == RdnaOpcode::VCmpLtF32, "VOP3 v_cmps_lt_f32 did not decode as v_cmp_lt_f32");
    const std::array<std::uint32_t, 3> cmpsTruF64{0xd0de0004u, 0x00020500u, 0xbf810000u};
    Check(Decode(cmpsTruF64).op == RdnaOpcode::VCmpTruF64, "VOP3 v_cmps_tru_f64 did not decode as v_cmp_tru_f64");
}

void Vop3OpcodeTakesBit16() {
    const std::array<std::uint32_t, 3> add3{0xd2db0011u, 0x04104100u, 0xbf810000u};
    const auto sum = Decode(add3);
    Check(sum.op == RdnaOpcode::VAdd3U32, "VOP3 opcode 0x16d with bit 16 set did not decode as v_add3_u32 (0x36d)");
    Check(sum.wordCount == 2u, "VOP3 v_add3_u32 is not two words");
    Check(sum.destination.kind == RdnaOperandKind::VectorRegister && sum.destination.reg == 17u, "VOP3 v_add3_u32 lost its vector destination");
    Check(sum.destination2.kind == RdnaOperandKind::Unknown, "VOP3 v_add3_u32 took bits 14:8 as a scalar destination");
    Check(sum.source0.kind == RdnaOperandKind::VectorRegister && sum.source0.reg == 0u && sum.source1.kind == RdnaOperandKind::ScalarRegister && sum.source1.reg == 32u && sum.source2.kind == RdnaOperandKind::VectorRegister && sum.source2.reg == 4u, "VOP3 v_add3_u32 lost a source");
    const std::array<std::uint32_t, 3> divScale{0xd2da0011u, 0x04104100u, 0xbf810000u};
    const auto scale = Decode(divScale);
    Check(scale.op == RdnaOpcode::VDivScaleF32, "VOP3 opcode 0x16d without bit 16 did not decode as v_div_scale_f32");
    Check(scale.destination2.kind == RdnaOperandKind::ScalarRegister && scale.destination2.reg == 0u, "VOP3 v_div_scale_f32 lost its scalar destination");
    for (const std::uint32_t opcode : {0x303u, 0x307u, 0x308u, 0x30du, 0x30eu, 0x314u, 0x346u, 0x347u, 0x351u, 0x354u, 0x357u, 0x35eu, 0x36du, 0x36fu, 0x371u, 0x372u}) {
        const std::array<std::uint32_t, 3> gcn{(0x34u << 26u) | ((opcode & 0x1ffu) << 17u) | ((opcode >> 9u) << 16u) | 1u, 0x04104100u, 0xbf810000u};
        const std::array<std::uint32_t, 3> rdna{(0x35u << 26u) | (opcode << 16u) | 1u, 0x04104100u, 0xbf810000u};
        if (Decode(gcn).op != DecodeRdnaEncodedInstruction(0u, rdna, 0u).op) {
            const auto what = "VOP3 opcode " + std::to_string(opcode) + " (bit 16 set) did not decode as the same RDNA opcode";
            Check(false, what.c_str());
        }
    }
    const std::array<std::uint32_t, 3> notRsq{(0x34u << 26u) | (0x1acu << 17u) | (1u << 16u) | 1u, 256u + 5u, 0xbf810000u};
    Check(Throws(notRsq), "VOP3 opcode 0x3ac (v_rsq_clamp_f32's low bits with bit 16 set) was accepted");
    for (const std::uint32_t select : {1u, 2u, 4u, 8u}) {
        const std::array<std::uint32_t, 3> half{(0x34u << 26u) | ((0x303u & 0x1ffu) << 17u) | (1u << 16u) | (select << 12u) | 1u, 0x04104100u, 0xbf810000u};
        Check(Throws(half), "VOP3 v_add_nc_u16 with an OP_SEL bit (15:12) set was accepted");
    }
    const std::array<std::uint32_t, 3> highScalar{0xd2da1011u, 0x04104100u, 0xbf810000u};
    const auto highScale = Decode(highScalar);
    Check(highScale.op == RdnaOpcode::VDivScaleF32 && highScale.destination2.kind == RdnaOperandKind::ScalarRegister && highScale.destination2.reg == 16u, "VOP3 v_div_scale_f32 writing s[16:17], which sets bit 12, stopped decoding");
}

void SdwaKeepsItsModifierWord() {
    const std::array<std::uint32_t, 3> compareToSgpr{0x7c0206f9u, 0x06018e02u, 0xbf810000u};
    const auto toSgpr = Decode(compareToSgpr);
    Check(toSgpr.op == RdnaOpcode::VCmpLtF32, "SDWA v_cmp_lt_f32 did not decode as its RDNA opcode");
    Check(toSgpr.wordCount == 2u, "a GCN VOPC SDWA instruction is not two words");
    Check(toSgpr.destination.kind == RdnaOperandKind::ScalarRegister && toSgpr.destination.reg == 14u, "SDWA v_cmp_lt_f32 with SD set did not write the SGPR pair its SDST names");
    Check(toSgpr.source0.kind == RdnaOperandKind::VectorRegister && toSgpr.source0.reg == 2u && toSgpr.source0.sdwaSel == 1u, "SDWA v_cmp_lt_f32 lost its first source or its byte select");
    Check(toSgpr.source1.kind == RdnaOperandKind::VectorRegister && toSgpr.source1.reg == 3u && toSgpr.source1.sdwaSel == 6u, "SDWA v_cmp_lt_f32 lost its second source");
    const std::array<std::uint32_t, 2> compareToVcc{0x7c0206f9u, 0x06060002u};
    Check(Decode(compareToVcc).destination.kind == RdnaOperandKind::VccLo, "SDWA v_cmp_lt_f32 with SD clear did not write VCC");
    const std::array<std::uint32_t, 2> compareExecToSgpr{0x7c2206f9u, 0x06018e02u};
    const auto execToSgpr = Decode(compareExecToSgpr);
    Check(execToSgpr.op == RdnaOpcode::VCmpxLtF32 && execToSgpr.destination.kind == RdnaOperandKind::ExecLo, "SDWA v_cmpx_lt_f32 did not write EXEC");
    Check(execToSgpr.destination2.kind == RdnaOperandKind::ScalarRegister && execToSgpr.destination2.reg == 14u, "SDWA v_cmpx_lt_f32 with SD set did not also write the SGPR pair its SDST names");
    const std::array<std::uint32_t, 2> compareExecToVcc{0x7c2206f9u, 0x06060002u};
    Check(Decode(compareExecToVcc).destination2.kind == RdnaOperandKind::VccLo, "SDWA v_cmpx_lt_f32 with SD clear did not also write VCC");
    const std::array<std::uint32_t, 2> add{0x060a0cf9u, 0x04060507u};
    const auto sum = Decode(add);
    Check(sum.op == RdnaOpcode::VAddF32 && sum.wordCount == 2u, "SDWA v_add_f32 did not decode as one two-word instruction");
    Check(sum.destination.kind == RdnaOperandKind::VectorRegister && sum.destination.reg == 5u && sum.destination.sdwaSel == 5u, "SDWA v_add_f32 lost its destination or its word select");
    Check(sum.source0.reg == 7u && sum.source0.sdwaSel == 6u && sum.source1.reg == 6u && sum.source1.sdwaSel == 4u, "SDWA v_add_f32 lost a source or its select");
    const std::array<std::uint32_t, 2> move{0x7e1002f9u, 0x00020609u};
    const auto moved = Decode(move);
    Check(moved.op == RdnaOpcode::VMovB32 && moved.wordCount == 2u, "SDWA v_mov_b32 did not decode as one two-word instruction");
    Check(moved.destination.reg == 8u && moved.source0.kind == RdnaOperandKind::VectorRegister && moved.source0.reg == 9u && moved.source0.sdwaSel == 2u, "SDWA v_mov_b32 lost its operands or its byte select");
    const std::array<std::uint32_t, 2> select{0x000a0cf9u, 0x06060607u};
    const auto selected = Decode(select);
    Check(selected.op == RdnaOpcode::VCndmaskB32 && selected.wordCount == 2u, "SDWA v_cndmask_b32 did not decode as its RDNA opcode in one two-word instruction");
    Check(selected.destination.reg == 5u && selected.source0.reg == 7u && selected.source1.reg == 6u, "SDWA v_cndmask_b32 lost its operands");
    const std::array<std::uint32_t, 1> truncated{0x7c0206f9u};
    Check(ThrowsOutOfRange(truncated), "a GCN SDWA instruction without its modifier word was not refused as truncated");
    const std::array<std::uint32_t, 2> promoted{0x4a1416f9u, 0x06060007u};
    Check(ThrowsMentioning(promoted, "VOP2_SDWA"), "SDWA v_add_i32, which AnyPS5 promotes to VOP3, was not refused as such");
}

void MovFedOpcodeDecode() {
    constexpr std::uint32_t src0 = 256u;

    const auto vop1 = [](std::uint32_t op) {
        return (0x3fu << 25u) | (1u << 17u) | (op << 9u) | src0;
    };
    const auto vop3_1 = [](std::uint32_t op) {
        return std::array<std::uint32_t, 2>{(0x34u << 26u) | (op << 17u) | 1u, src0};
    };

    Check(Decode(std::array<std::uint32_t, 1>{vop1(0x09u)}).op == RdnaOpcode::VMovB32, "VOP1 v_mov_fed_b32 did not decode as VMovB32");
    Check(Decode(vop3_1(0x189u)).op == RdnaOpcode::VMovB32, "VOP3 v_mov_fed_b32 did not decode as VMovB32");
}

void Sop2DecodesItsOpcodes() {
    const auto sop2 = [](std::uint32_t op, std::uint32_t source1) {
        return (2u << 30u) | (op << 23u) | (2u << 16u) | (source1 << 8u) | 4u;
    };
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 6> named{{
        {0x0bu, RdnaOpcode::SCselectB64}, {0x0eu, RdnaOpcode::SAndB32}, {0x1eu, RdnaOpcode::SLshlB32},
        {0x26u, RdnaOpcode::SMulI32}, {0x27u, RdnaOpcode::SBfeU32}, {0x2cu, RdnaOpcode::SAbsdiffI32},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = Decode(std::array<std::uint32_t, 2>{sop2(op, 6u), 0xbf810000u});
        if (instruction.op != expected || instruction.wordCount != 1u) {
            const auto what = "SOP2 opcode " + std::to_string(op) + " did not decode as its one-word RDNA opcode";
            Check(false, what.c_str());
        }
        Check(instruction.destination.kind == RdnaOperandKind::ScalarRegister && instruction.destination.reg == 2u, "a SOP2 instruction lost its scalar destination");
        Check(instruction.source0.kind == RdnaOperandKind::ScalarRegister && instruction.source0.reg == 4u && instruction.source1.kind == RdnaOperandKind::ScalarRegister && instruction.source1.reg == 6u, "a SOP2 instruction lost a scalar source");
    }
    const auto masked = Decode(std::array<std::uint32_t, 3>{sop2(0x0eu, 255u), 0x12345678u, 0xbf810000u});
    Check(masked.op == RdnaOpcode::SAndB32 && masked.wordCount == 2u, "s_and_b32 with a literal is not two words");
    Check(masked.source1.kind == RdnaOperandKind::LiteralConstant && masked.source1.value == 0x12345678u, "s_and_b32 lost its literal");
}

void Vop2ReversedShiftsSwapTheirSources() {
    const auto vop2 = [](std::uint32_t op, std::uint32_t source0) {
        return (op << 25u) | (1u << 17u) | (3u << 9u) | source0;
    };
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 3> shifts{{
        {0x15u, RdnaOpcode::VLshrrevB32}, {0x17u, RdnaOpcode::VAshrrevI32}, {0x19u, RdnaOpcode::VLshlrevB32},
    }};
    for (const auto& [op, expected] : shifts) {
        const auto vector = Decode(std::array<std::uint32_t, 2>{vop2(op, 256u + 2u), 0xbf810000u});
        Check(vector.op == expected && vector.wordCount == 1u, "a GCN VOP2 shift did not decode as its RDNA reversed opcode");
        Check(vector.destination.kind == RdnaOperandKind::VectorRegister && vector.destination.reg == 1u, "a GCN VOP2 shift lost its vector destination");
        Check(vector.source0.kind == RdnaOperandKind::VectorRegister && vector.source0.reg == 3u, "a GCN VOP2 shift's count (vsrc1) is not the reversed opcode's first source");
        Check(vector.source1.kind == RdnaOperandKind::VectorRegister && vector.source1.reg == 2u, "a GCN VOP2 shift's value (src0) is not the reversed opcode's second source");
        const auto scalar = Decode(std::array<std::uint32_t, 2>{vop2(op, 5u), 0xbf810000u});
        Check(scalar.op == expected && scalar.source0.kind == RdnaOperandKind::VectorRegister && scalar.source0.reg == 3u, "a GCN VOP2 shift of an SGPR value lost its count");
        Check(scalar.source1.kind == RdnaOperandKind::ScalarRegister && scalar.source1.reg == 5u, "a GCN VOP2 shift of an SGPR value lost the SGPR");
        const auto literal = Decode(std::array<std::uint32_t, 3>{vop2(op, 255u), 0x12345678u, 0xbf810000u});
        Check(literal.op == expected && literal.wordCount == 2u, "a GCN VOP2 shift of a literal value is not two words");
        Check(literal.source0.kind == RdnaOperandKind::VectorRegister && literal.source0.reg == 3u, "a GCN VOP2 shift of a literal value lost its count");
        Check(literal.source1.kind == RdnaOperandKind::LiteralConstant && literal.source1.value == 0x12345678u, "a GCN VOP2 shift of a literal value lost the literal");
    }
}

void Vop3ReversedShiftsSwapTheirSources() {
    const auto vop3 = [](std::uint32_t op) {
        return std::array<std::uint32_t, 3>{(0x34u << 26u) | (op << 17u) | 1u, (256u + 4u) | ((256u + 6u) << 9u), 0xbf810000u};
    };
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 6> shifts{{
        {0x115u, RdnaOpcode::VLshrrevB32}, {0x117u, RdnaOpcode::VAshrrevI32}, {0x119u, RdnaOpcode::VLshlrevB32},
        {0x161u, RdnaOpcode::VLshlrevB64}, {0x162u, RdnaOpcode::VLshrrevB64}, {0x163u, RdnaOpcode::VAshrrevI64},
    }};
    for (const auto& [op, expected] : shifts) {
        const auto plain = Decode(vop3(op));
        if (plain.op != expected || plain.wordCount != 2u) {
            const auto what = "GCN VOP3 shift " + std::to_string(op) + " did not decode as its two-word RDNA reversed opcode";
            Check(false, what.c_str());
        }
        Check(plain.source0.kind == RdnaOperandKind::VectorRegister && plain.source0.reg == 6u, "a GCN VOP3 shift's count (src1) is not the reversed opcode's first source");
        Check(plain.source1.kind == RdnaOperandKind::VectorRegister && plain.source1.reg == 4u, "a GCN VOP3 shift's value (src0) is not the reversed opcode's second source");
    }
}

}

int main() {
    try {
        SetregImmKeepsItsLiteral();
        DppIsRefusedByName();
        MtbufKeepsItsFormat();
        MubufAddr64Decodes();
        RsqClampIsTagged();
        LegacyAndClampVop1Decode();
        PkaccumReadsItsDestination();
        SopkComparesAndAdd();
        SmrdLiteralOffset();
        RefusalsKeepAReportName();
        Vop3FormsOfMappedVop2AndVopcDecode();
        SdwaKeepsItsModifierWord();
        Vop3OpcodeTakesBit16();
        MovFedOpcodeDecode();
        Sop2DecodesItsOpcodes();
        Vop2ReversedShiftsSwapTheirSources();
        Vop3ReversedShiftsSwapTheirSources();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN decode tests passed");
    return failures == 0 ? 0 : 1;
}
