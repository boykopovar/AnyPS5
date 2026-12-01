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

bool IsVector(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::VectorRegister && operand.reg == reg;
}

bool IsScalar(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::ScalarRegister && operand.reg == reg;
}

constexpr std::uint32_t Smrd(std::uint32_t opcode, std::uint32_t sdst, std::uint32_t sbase, bool immediate, std::uint32_t offset) {
    return (0x18u << 27u) | (opcode << 22u) | (sdst << 15u) | (sbase << 9u) | (immediate ? 1u << 8u : 0u) | offset;
}

RdnaInstruction DecodeSmrd(std::uint32_t word) {
    const std::array<std::uint32_t, 2> words{word, 0xbf810000u};
    return DecodeGcnInstruction(0u, words, 0u);
}

void NamedSmrdLoadsDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 10> named{{
        {0x00u, RdnaOpcode::SLoadDword}, {0x01u, RdnaOpcode::SLoadDwordx2}, {0x02u, RdnaOpcode::SLoadDwordx4},
        {0x03u, RdnaOpcode::SLoadDwordx8}, {0x04u, RdnaOpcode::SLoadDwordx16}, {0x08u, RdnaOpcode::SBufferLoadDword},
        {0x09u, RdnaOpcode::SBufferLoadDwordx2}, {0x0au, RdnaOpcode::SBufferLoadDwordx4}, {0x0bu, RdnaOpcode::SBufferLoadDwordx8},
        {0x0cu, RdnaOpcode::SBufferLoadDwordx16},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = DecodeSmrd(Smrd(op, 8u, 2u, true, 1u));
        if (instruction.op != expected || instruction.wordCount != 1u) {
            const auto what = "GCN SMRD opcode " + std::to_string(op) + " did not decode as its one-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void SmrdKeepsItsRegisters() {
    const auto load = DecodeSmrd(Smrd(0x02u, 12u, 3u, true, 0x10u));
    Check(IsScalar(load.destination, 12u), "s_load_dwordx4 lost its destination SGPR");
    Check(IsScalar(load.source0, 6u), "s_load_dwordx4 did not read its base from the SGPR pair its SBASE field names");
    Check(load.memoryOffset == 0x40 && load.source1.kind == RdnaOperandKind::Null, "s_load_dwordx4 did not turn its dword offset into bytes without an SGPR offset");
    const auto buffer = DecodeSmrd(Smrd(0x08u, 20u, 4u, false, 3u));
    Check(buffer.op == RdnaOpcode::SBufferLoadDword && buffer.wordCount == 1u, "s_buffer_load_dword with an SGPR offset did not decode as one word");
    Check(IsScalar(buffer.destination, 20u) && IsScalar(buffer.source0, 8u), "s_buffer_load_dword lost its destination or descriptor SGPRs");
    Check(IsScalar(buffer.source1, 3u) && buffer.memoryOffset == 0, "s_buffer_load_dword did not take its offset from the SGPR its OFFSET field names");
    const auto fromM0 = DecodeSmrd(Smrd(0x08u, 20u, 4u, false, 124u));
    Check(fromM0.source1.kind == RdnaOperandKind::M0 && fromM0.memoryOffset == 0, "s_buffer_load_dword did not take its offset from M0");
}

void SmrdMemtimeDecodes() {
    const auto clock = DecodeSmrd(Smrd(0x1eu, 10u, 0u, false, 0u));
    Check(clock.op == RdnaOpcode::SMemtime && clock.wordCount == 1u, "s_memtime did not decode as its one-word RDNA opcode");
    Check(IsScalar(clock.destination, 10u), "s_memtime lost its destination SGPR pair");
}

struct MubufFields {
    std::uint32_t offset = 0;
    bool offen = false;
    bool idxen = false;
    bool glc = false;
    bool slc = false;
    std::uint32_t vaddr = 1;
    std::uint32_t vdata = 4;
    std::uint32_t srsrc = 2;
    std::uint32_t soffset = 128;
};

RdnaInstruction DecodeMubuf(std::uint32_t op, const MubufFields& fields) {
    const std::array<std::uint32_t, 3> words{
        (0x38u << 26u) | (op << 18u) | ((fields.glc ? 1u : 0u) << 14u) | ((fields.idxen ? 1u : 0u) << 13u) | ((fields.offen ? 1u : 0u) << 12u) | fields.offset,
        (fields.soffset << 24u) | ((fields.slc ? 1u : 0u) << 22u) | (fields.srsrc << 16u) | (fields.vdata << 8u) | fields.vaddr,
        0xbf810000u,
    };
    return DecodeGcnInstruction(0u, words, 0u);
}

void NamedMubufOpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 20> named{{
        {0x00u, RdnaOpcode::BufferLoadFormatX}, {0x03u, RdnaOpcode::BufferLoadFormatXyzw}, {0x04u, RdnaOpcode::BufferStoreFormatX},
        {0x07u, RdnaOpcode::BufferStoreFormatXyzw}, {0x08u, RdnaOpcode::BufferLoadUbyte}, {0x0cu, RdnaOpcode::BufferLoadDword},
        {0x0du, RdnaOpcode::BufferLoadDwordx2}, {0x0eu, RdnaOpcode::BufferLoadDwordx4}, {0x0fu, RdnaOpcode::BufferLoadDwordx3},
        {0x18u, RdnaOpcode::BufferStoreByte}, {0x1au, RdnaOpcode::BufferStoreShort}, {0x1cu, RdnaOpcode::BufferStoreDword},
        {0x1du, RdnaOpcode::BufferStoreDwordx2}, {0x1eu, RdnaOpcode::BufferStoreDwordx4}, {0x1fu, RdnaOpcode::BufferStoreDwordx3},
        {0x30u, RdnaOpcode::BufferAtomicSwap}, {0x31u, RdnaOpcode::BufferAtomicCmpswap}, {0x32u, RdnaOpcode::BufferAtomicAdd},
        {0x38u, RdnaOpcode::BufferAtomicUmax}, {0x50u, RdnaOpcode::BufferAtomicSwapX2},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = DecodeMubuf(op, {});
        if (instruction.op != expected || instruction.wordCount != 2u) {
            const auto what = "GCN MUBUF opcode " + std::to_string(op) + " did not decode as its two-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void MubufKeepsItsFieldsAndRegisters() {
    const auto load = DecodeMubuf(0x0cu, {.offset = 0xabcu, .offen = true, .glc = true, .vaddr = 3u, .vdata = 9u, .srsrc = 5u, .soffset = 7u});
    Check(load.memoryOffset == 0xabcu, "buffer_load_dword lost its 12-bit offset");
    Check(load.offen && !load.idxen && load.glc && !load.slc && !load.dlc, "buffer_load_dword changed its OFFEN, IDXEN, GLC or SLC bit");
    Check(IsVector(load.destination, 9u) && IsVector(load.source0, 3u), "buffer_load_dword lost its data or address VGPR");
    Check(IsScalar(load.source1, 20u), "buffer_load_dword did not read its descriptor from the SGPR quad its SRSRC field names");
    Check(IsScalar(load.source2, 7u), "buffer_load_dword lost its SGPR offset");
    const auto store = DecodeMubuf(0x1eu, {.idxen = true, .slc = true, .vaddr = 6u, .vdata = 10u, .srsrc = 1u});
    Check(store.idxen && !store.offen && store.slc && !store.glc, "buffer_store_dwordx4 changed its IDXEN, OFFEN, SLC or GLC bit");
    Check(IsVector(store.destination, 10u) && IsVector(store.source0, 6u) && IsScalar(store.source1, 4u), "buffer_store_dwordx4 lost its data, address or descriptor registers");
    Check(store.source2.kind == RdnaOperandKind::IntegerInlineConstant && store.source2.value == 0u, "buffer_store_dwordx4 lost its inline-constant zero offset");
}

void MubufCacheInvalidationsDecode() {
    Check(DecodeMubuf(0x71u, {.vaddr = 0u, .vdata = 0u, .srsrc = 0u}).op == RdnaOpcode::BufferGl0Inv, "buffer_wbinvl1 did not decode as buffer_gl0_inv");
    Check(DecodeMubuf(0x70u, {.vaddr = 0u, .vdata = 0u, .srsrc = 0u}).op == RdnaOpcode::BufferGl0Inv, "buffer_wbinvl1_vol did not decode as buffer_gl0_inv");
}

struct MimgFields {
    std::uint32_t dmask = 1;
    bool glc = false;
    bool array = false;
    bool r128 = false;
    bool slc = false;
    std::uint32_t vaddr = 2;
    std::uint32_t vdata = 8;
    std::uint32_t srsrc = 3;
    std::uint32_t ssamp = 2;
};

RdnaInstruction DecodeMimg(std::uint32_t op, const MimgFields& fields) {
    const std::array<std::uint32_t, 3> words{
        (0x3cu << 26u) | ((fields.slc ? 1u : 0u) << 25u) | (op << 18u) | ((fields.r128 ? 1u : 0u) << 15u) | ((fields.array ? 1u : 0u) << 14u) | ((fields.glc ? 1u : 0u) << 13u) | (fields.dmask << 8u),
        (fields.ssamp << 21u) | (fields.srsrc << 16u) | (fields.vdata << 8u) | fields.vaddr,
        0xbf810000u,
    };
    return DecodeGcnInstruction(0u, words, 0u);
}

void NamedMimgOpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 9> named{{
        {0x00u, RdnaOpcode::ImageLoad}, {0x01u, RdnaOpcode::ImageLoadMip}, {0x08u, RdnaOpcode::ImageStore},
        {0x0eu, RdnaOpcode::ImageGetResinfo}, {0x11u, RdnaOpcode::ImageAtomicAdd}, {0x20u, RdnaOpcode::ImageSample},
        {0x24u, RdnaOpcode::ImageSample}, {0x40u, RdnaOpcode::ImageGather4}, {0x60u, RdnaOpcode::ImageGetLod},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = DecodeMimg(op, {});
        if (instruction.op != expected || instruction.wordCount != 2u || instruction.imageOpcodeId != op) {
            const auto what = "GCN MIMG opcode " + std::to_string(op) + " did not decode as its two-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void MimgArrayBitPicksTheDimension() {
    const auto flat = DecodeMimg(0x20u, {.dmask = 0xfu});
    Check(flat.imageDimension == RdnaImageDimension::Dim2D && flat.imageAddressComponents == 2u, "image_sample without DA did not address a 2D image with two coordinates");
    const auto layered = DecodeMimg(0x20u, {.dmask = 0xfu, .array = true});
    Check(layered.imageDimension == RdnaImageDimension::Dim2DArray && layered.imageAddressComponents == 3u, "image_sample with DA did not address a 2D array with three coordinates");
    const auto load = DecodeMimg(0x00u, {.array = true});
    Check(load.imageDimension == RdnaImageDimension::Dim2DArray, "image_load with DA did not address a 2D array");
}

void MimgKeepsItsFieldsAndRegisters() {
    const auto sample = DecodeMimg(0x24u, {.dmask = 0x7u, .glc = true, .slc = true, .vaddr = 4u, .vdata = 12u, .srsrc = 5u, .ssamp = 6u});
    Check(sample.imageDmask == 0x7u && sample.dataComponents == 3u && sample.dataDwordCount == 3u, "image_sample_l lost its data mask");
    Check(sample.glc && sample.slc && !sample.dlc && !sample.imageR128, "image_sample_l changed its GLC, SLC or R128 bit");
    Check((sample.imageSampleFlags & RdnaImageSampleFlagLod) != 0u && sample.imageAddressComponents == 3u, "image_sample_l did not read a level after its two coordinates");
    Check(IsVector(sample.destination, 12u) && IsVector(sample.source0, 4u), "image_sample_l lost its data or address VGPR");
    Check(IsScalar(sample.source1, 20u) && IsScalar(sample.source2, 24u), "image_sample_l did not read its resource and sampler from the SGPR quads its SRSRC and SSAMP fields name");
    const auto narrow = DecodeMimg(0x08u, {.dmask = 0x3u, .r128 = true, .srsrc = 4u});
    Check(narrow.imageR128 && narrow.imageDmask == 0x3u && IsScalar(narrow.source1, 16u), "image_store with R128 lost the bit, its data mask or its resource SGPRs");
    const auto gather = DecodeMimg(0x40u, {.dmask = 0x2u});
    Check(gather.dataComponents == 4u && gather.imageDmask == 0x2u, "image_gather4 did not return four texels of the one component its data mask names");
}

}

int main() {
    try {
        NamedSmrdLoadsDecode();
        SmrdKeepsItsRegisters();
        SmrdMemtimeDecodes();
        NamedMubufOpcodesDecode();
        MubufKeepsItsFieldsAndRegisters();
        MubufCacheInvalidationsDecode();
        NamedMimgOpcodesDecode();
        MimgArrayBitPicksTheDimension();
        MimgKeepsItsFieldsAndRegisters();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN memory decode tests passed");
    return failures == 0 ? 0 : 1;
}
