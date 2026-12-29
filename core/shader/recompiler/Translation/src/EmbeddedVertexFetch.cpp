#include "Translation/EmbeddedVertexFetch.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <stdexcept>

namespace ShaderRecompiler {

namespace {

constexpr std::uint32_t kScalarSlotCount = 108;
constexpr std::uint32_t kVectorSlotCount = 256;
constexpr std::uint32_t kVccLoSlot = 106;
constexpr std::uint32_t kVccHiSlot = 107;
constexpr std::uint32_t kEmbeddedFetchRegisterShift = 8;
constexpr std::uint32_t kVertexIndexVgpr = 5;
constexpr std::uint32_t kInstanceIndexVgpr = 8;

enum class SgprValueKind {
    Unknown,
    Constant,
    AttributeTable,
    Attribute,
    BufferTable,
    Buffer,
    FormatWord
};

struct SgprValue {
    SgprValueKind kind = SgprValueKind::Unknown;
    std::int32_t attributeId = -1;
    std::uint32_t constant = 0;
    std::uint32_t dword = 0;
    std::vector<std::uint32_t> loadPcs;
};

using ScalarBank = std::array<SgprValue, kScalarSlotCount>;
using VectorLaneMap = std::map<std::uint64_t, SgprValue>;

bool isScalarOperand(const RdnaOperand& operand) {
    return operand.kind == RdnaOperandKind::ScalarRegister || operand.kind == RdnaOperandKind::VccLo || operand.kind == RdnaOperandKind::VccHi;
}

bool isVectorOperand(const RdnaOperand& operand) {
    return operand.kind == RdnaOperandKind::VectorRegister;
}

std::uint32_t scalarSlot(const RdnaOperand& operand) {
    switch (operand.kind) {
    case RdnaOperandKind::VccLo:
        return kVccLoSlot;
    case RdnaOperandKind::VccHi:
        return kVccHiSlot;
    default:
        return operand.reg;
    }
}

std::uint64_t vectorLaneKey(std::uint32_t reg, std::uint32_t lane) {
    return (static_cast<std::uint64_t>(reg) << 32u) | lane;
}

std::uint32_t normalizeLane(std::uint32_t lane, std::uint32_t waveSize) {
    return lane % waveSize;
}

void clearVectorLanes(VectorLaneMap& lanes, std::uint32_t reg) {
    const auto first = lanes.lower_bound(vectorLaneKey(reg, 0u));
    const auto last = lanes.lower_bound(vectorLaneKey(reg + 1u, 0u));
    lanes.erase(first, last);
}

void clearScalarRange(ScalarBank& sgprs, const RdnaOperand& dst, std::uint32_t size) {
    if (!isScalarOperand(dst)) {
        return;
    }
    const auto slot = scalarSlot(dst);
    for (std::uint32_t i = 0u; i < size && slot + i < sgprs.size(); i++) {
        sgprs[slot + i] = SgprValue{};
    }
}

bool tryConstantOperand(const ScalarBank& sgprs, const RdnaOperand& operand, std::uint32_t& value) {
    switch (operand.kind) {
    case RdnaOperandKind::LiteralConstant:
    case RdnaOperandKind::IntegerInlineConstant:
    case RdnaOperandKind::FloatInlineConstant:
        value = operand.value;
        return true;
    case RdnaOperandKind::Null:
        value = 0u;
        return true;
    default:
        break;
    }
    if (isScalarOperand(operand) && scalarSlot(operand) < sgprs.size() && sgprs[scalarSlot(operand)].kind == SgprValueKind::Constant) {
        value = sgprs[scalarSlot(operand)].constant;
        return true;
    }
    return false;
}

bool trySmemOffset(const ScalarBank& sgprs, const RdnaInstruction& inst, std::uint32_t& rawOffset) {
    std::uint32_t base = 0u;
    if (!tryConstantOperand(sgprs, inst.source1, base)) {
        return false;
    }
    const std::uint64_t value = static_cast<std::uint64_t>(base) + inst.memoryOffset;
    if (value > 0xFFFFFFFFull) {
        return false;
    }
    rawOffset = static_cast<std::uint32_t>(value);
    return true;
}

bool isScalarLoad(RdnaOpcode opcode) {
    switch (opcode) {
    case RdnaOpcode::SLoadDword:
    case RdnaOpcode::SLoadDwordx2:
    case RdnaOpcode::SLoadDwordx4:
    case RdnaOpcode::SLoadDwordx8:
    case RdnaOpcode::SLoadDwordx16:
        return true;
    default:
        return false;
    }
}

bool isFormattedBufferLoad(RdnaOpcode opcode) {
    switch (opcode) {
    case RdnaOpcode::BufferLoadFormatX:
    case RdnaOpcode::BufferLoadFormatXy:
    case RdnaOpcode::BufferLoadFormatXyz:
    case RdnaOpcode::BufferLoadFormatXyzw:
        return true;
    default:
        return false;
    }
}

bool hasStatusResult(const RdnaInstruction& inst) {
    if (inst.family == RdnaInstructionFamily::MIMG) return (inst.rawWords[0] & 0x00030000u) != 0u;
    return (inst.family == RdnaInstructionFamily::MUBUF || inst.family == RdnaInstructionFamily::MTBUF) && (inst.rawWords[1] & 0x00800000u) != 0u;
}

bool isAttributePropagationAlu(RdnaOpcode opcode) {
    switch (opcode) {
    case RdnaOpcode::SBfeU32:
    case RdnaOpcode::SAndB32:
    case RdnaOpcode::SAddI32:
    case RdnaOpcode::SAddU32:
    case RdnaOpcode::SLshlB32:
        return true;
    default:
        return false;
    }
}

bool isWord3VFormatSelect(const ScalarBank& sgprs, const RdnaInstruction& inst);
std::optional<SgprValue> formatWord(const ScalarBank& sgprs, const RdnaInstruction& inst);

bool overwritesScalarProvenance(const ScalarBank& sgprs, const RdnaInstruction& inst) {
    if (inst.op == RdnaOpcode::SCselectB32) {
        return !isWord3VFormatSelect(sgprs, inst);
    }
    switch (inst.op) {
    case RdnaOpcode::SMovB32:
    case RdnaOpcode::SMovkI32:
    case RdnaOpcode::SMovreldB32:
    case RdnaOpcode::SMovreldB64:
    case RdnaOpcode::SMovrelsd2B32:
    case RdnaOpcode::SMovrelsB32:
    case RdnaOpcode::SMovrelsB64:
    case RdnaOpcode::SGetregB32:
    case RdnaOpcode::SCmovkI32:
    case RdnaOpcode::VReadlaneB32:
    case RdnaOpcode::SBfeU32:
    case RdnaOpcode::SAndB32:
    case RdnaOpcode::SAddI32:
    case RdnaOpcode::SAddU32:
    case RdnaOpcode::SLshlB32:
        return false;
    default:
        break;
    }
    switch (inst.family) {
    case RdnaInstructionFamily::SOP1:
    case RdnaInstructionFamily::SOP2:
        return isScalarOperand(inst.destination);
    case RdnaInstructionFamily::SOPK:
        return isScalarOperand(inst.destination);
    case RdnaInstructionFamily::SMEM:
        if (inst.op >= RdnaOpcode::SAtomicAdd && inst.op <= RdnaOpcode::SStoreDwordx4) {
            return inst.glc && isScalarOperand(inst.destination);
        }
        return isScalarOperand(inst.destination) && !isScalarLoad(inst.op);
    case RdnaInstructionFamily::VOP1:
    case RdnaInstructionFamily::VOP2:
    case RdnaInstructionFamily::VOP3:
    case RdnaInstructionFamily::VOP3P:
    case RdnaInstructionFamily::VOPC:
        return isScalarOperand(inst.destination) || isScalarOperand(inst.destination2);
    default:
        return false;
    }
}

std::uint32_t scalarBfeU32(std::uint32_t source, std::uint32_t field) {
    const std::uint32_t count = std::min((field >> 16u) & 0x7fu, 32u);
    if (count == 0u) {
        return 0u;
    }
    const std::uint32_t shifted = source >> (field & 31u);
    return count == 32u ? shifted : shifted & ((1u << count) - 1u);
}

std::int32_t bufferAttributeFromOffset(std::uint32_t rawOffset, std::uint32_t dword) {
    return static_cast<std::int32_t>((rawOffset + dword * 4u) / 16u);
}

std::uint32_t decodedDstSize(const RdnaInstruction& inst) {
    return std::max<std::uint32_t>(inst.dataDwordCount, 1u);
}

std::uint32_t overwrittenScalarDwords(const RdnaInstruction& inst, std::uint32_t waveSize) {
    if (inst.op == RdnaOpcode::SMemtime || inst.op == RdnaOpcode::SMemrealtime) return 2u;
    if (inst.op == RdnaOpcode::VReadfirstlaneB32 || inst.op == RdnaOpcode::VReadlaneB32) return 1u;
    if (inst.family == RdnaInstructionFamily::VOP1 || inst.family == RdnaInstructionFamily::VOP2 ||
        inst.family == RdnaInstructionFamily::VOP3 || inst.family == RdnaInstructionFamily::VOP3P ||
        inst.family == RdnaInstructionFamily::VOPC) {
        return waveSize == 64u ? 2u : 1u;
    }
    return decodedDstSize(inst);
}

std::uint32_t embeddedFetchDstSize(const RdnaInstruction& inst) {
    switch (inst.op) {
    case RdnaOpcode::VMadU64U32:
    case RdnaOpcode::VMadI64I32:
    case RdnaOpcode::VFmaF64:
    case RdnaOpcode::VAddF64:
    case RdnaOpcode::VMulF64:
    case RdnaOpcode::VMinF64:
    case RdnaOpcode::VMaxF64:
    case RdnaOpcode::VLdexpF64:
    case RdnaOpcode::VCvtF64I32:
    case RdnaOpcode::VCvtF64F32:
    case RdnaOpcode::VCvtF64U32:
    case RdnaOpcode::VTruncF64:
    case RdnaOpcode::VCeilF64:
    case RdnaOpcode::VRndneF64:
    case RdnaOpcode::VFloorF64:
    case RdnaOpcode::VFrexpMantF64:
    case RdnaOpcode::VFractF64:
    case RdnaOpcode::VRcpF64:
    case RdnaOpcode::VRsqF64:
    case RdnaOpcode::VSqrtF64:
    case RdnaOpcode::VTrigPreopF64:
    case RdnaOpcode::VDivScaleF64:
    case RdnaOpcode::VDivFmasF64:
    case RdnaOpcode::VDivFixupF64:
    case RdnaOpcode::VLshlrevB64:
    case RdnaOpcode::VLshrrevB64:
    case RdnaOpcode::VAshrrevI64:
    case RdnaOpcode::VQsadPkU16U8:
    case RdnaOpcode::VMqsadPkU16U8:
        return 2u;
    case RdnaOpcode::VMqsadU32U8:
        return 4u;
    default:
        return decodedDstSize(inst);
    }
}

void applyScalarState(ScalarBank& sgprs, const RdnaInstruction& inst, std::uint32_t waveSize, bool trackVectorLanes, VectorLaneMap& vectorLanes) {
    const auto format = formatWord(sgprs, inst);
    const bool overwrites = overwritesScalarProvenance(sgprs, inst);
    switch (inst.op) {
    case RdnaOpcode::VWritelaneB32: {
        std::uint32_t lane = 0u;
        if (trackVectorLanes && isVectorOperand(inst.destination) && isScalarOperand(inst.source0) && scalarSlot(inst.source0) < sgprs.size() && tryConstantOperand(sgprs, inst.source1, lane)) {
            vectorLanes[vectorLaneKey(inst.destination.reg, normalizeLane(lane, waveSize))] = sgprs[scalarSlot(inst.source0)];
        } else if (isVectorOperand(inst.destination)) {
            clearVectorLanes(vectorLanes, inst.destination.reg);
        }
        break;
    }
    case RdnaOpcode::VReadlaneB32: {
        std::uint32_t lane = 0u;
        if (trackVectorLanes && isScalarOperand(inst.destination) && scalarSlot(inst.destination) < sgprs.size() && isVectorOperand(inst.source0) && tryConstantOperand(sgprs, inst.source1, lane)) {
            const auto found = vectorLanes.find(vectorLaneKey(inst.source0.reg, normalizeLane(lane, waveSize)));
            sgprs[scalarSlot(inst.destination)] = found != vectorLanes.end() ? found->second : SgprValue{};
        } else if (isScalarOperand(inst.destination)) {
            clearScalarRange(sgprs, inst.destination, 1u);
        }
        break;
    }
    case RdnaOpcode::SMovB32:
        if (isScalarOperand(inst.destination) && isScalarOperand(inst.source0) && scalarSlot(inst.source0) < sgprs.size()) {
            sgprs[scalarSlot(inst.destination)] = sgprs[scalarSlot(inst.source0)];
        } else if (isScalarOperand(inst.destination)) {
            std::uint32_t value = 0u;
            if (tryConstantOperand(sgprs, inst.source0, value)) {
                auto& dst = sgprs[scalarSlot(inst.destination)];
                dst = SgprValue{};
                dst.kind = SgprValueKind::Constant;
                dst.constant = value;
            } else {
                clearScalarRange(sgprs, inst.destination, 1u);
            }
        }
        break;
    case RdnaOpcode::SMovreldB32:
    case RdnaOpcode::SMovreldB64:
    case RdnaOpcode::SMovrelsd2B32:
        sgprs.fill(SgprValue{});
        break;
    case RdnaOpcode::SMovrelsB32:
    case RdnaOpcode::SMovrelsB64:
        if (isScalarOperand(inst.destination)) {
            clearScalarRange(sgprs, inst.destination, decodedDstSize(inst));
        }
        break;
    case RdnaOpcode::SMovkI32:
        if (isScalarOperand(inst.destination)) {
            auto& dst = sgprs[scalarSlot(inst.destination)];
            dst = SgprValue{};
            dst.kind = SgprValueKind::Constant;
            dst.constant = inst.source0.value;
        }
        break;
    case RdnaOpcode::SGetregB32:
    case RdnaOpcode::SCmovkI32:
        if (isScalarOperand(inst.destination)) {
            clearScalarRange(sgprs, inst.destination, 1u);
        }
        break;
    default:
        if (inst.family == RdnaInstructionFamily::SMEM && IsScalarMemoryAtomicOpcode(inst.op)) {
            if (inst.glc && isScalarOperand(inst.destination)) {
                clearScalarRange(sgprs, inst.destination, ScalarMemoryAtomicReturnDwords(inst.op));
            }
        } else if (isScalarLoad(inst.op)) {
            if (isScalarOperand(inst.source0) && scalarSlot(inst.source0) < sgprs.size() && sgprs[scalarSlot(inst.source0)].kind == SgprValueKind::AttributeTable) {
                std::uint32_t rawOffset = 0u;
                if (trySmemOffset(sgprs, inst, rawOffset)) {
                    const auto slot = scalarSlot(inst.destination);
                    const std::int32_t index = static_cast<std::int32_t>(rawOffset / 4u);
                    for (std::uint32_t i = 0u; i < decodedDstSize(inst) && slot + i < sgprs.size(); i++) {
                        auto& dst = sgprs[slot + i];
                        dst = SgprValue{};
                        dst.kind = SgprValueKind::Attribute;
                        dst.attributeId = index + static_cast<std::int32_t>(i);
                        dst.loadPcs.push_back(inst.programCounter);
                    }
                } else {
                    clearScalarRange(sgprs, inst.destination, decodedDstSize(inst));
                }
            } else if (isScalarOperand(inst.source0) && scalarSlot(inst.source0) < sgprs.size() && sgprs[scalarSlot(inst.source0)].kind == SgprValueKind::BufferTable) {
                const auto slot = scalarSlot(inst.destination);
                std::uint32_t rawOffset = 0u;
                if (trySmemOffset(sgprs, inst, rawOffset)) {
                    for (std::uint32_t i = 0u; i < decodedDstSize(inst) && slot + i < sgprs.size(); i++) {
                        auto& dst = sgprs[slot + i];
                        dst = SgprValue{};
                        dst.kind = SgprValueKind::Buffer;
                        dst.attributeId = bufferAttributeFromOffset(rawOffset, i);
                        dst.dword = i;
                        dst.loadPcs.push_back(inst.programCounter);
                    }
                } else if (isScalarOperand(inst.source1) && scalarSlot(inst.source1) < sgprs.size() && sgprs[scalarSlot(inst.source1)].kind == SgprValueKind::Attribute && (inst.memoryOffset & 0x3u) == 0u) {
                    const auto attribute = sgprs[scalarSlot(inst.source1)];
                    for (std::uint32_t i = 0u; i < decodedDstSize(inst) && slot + i < sgprs.size(); i++) {
                        auto& dst = sgprs[slot + i];
                        dst = SgprValue{};
                        dst.kind = SgprValueKind::Buffer;
                        dst.attributeId = attribute.attributeId;
                        dst.dword = i;
                        dst.loadPcs = attribute.loadPcs;
                        dst.loadPcs.push_back(inst.programCounter);
                    }
                } else {
                    clearScalarRange(sgprs, inst.destination, decodedDstSize(inst));
                }
            } else {
                clearScalarRange(sgprs, inst.destination, decodedDstSize(inst));
            }
        } else if (isAttributePropagationAlu(inst.op)) {
            if (isScalarOperand(inst.destination) && isScalarOperand(inst.source0) && scalarSlot(inst.source0) < sgprs.size() && sgprs[scalarSlot(inst.source0)].kind == SgprValueKind::Attribute) {
                sgprs[scalarSlot(inst.destination)] = sgprs[scalarSlot(inst.source0)];
            } else if (isScalarOperand(inst.destination)) {
                std::uint32_t src0 = 0u;
                std::uint32_t src1 = 0u;
                if (tryConstantOperand(sgprs, inst.source0, src0) && tryConstantOperand(sgprs, inst.source1, src1)) {
                    auto& dst = sgprs[scalarSlot(inst.destination)];
                    dst = SgprValue{};
                    dst.kind = SgprValueKind::Constant;
                    switch (inst.op) {
                    case RdnaOpcode::SAndB32:
                        dst.constant = src0 & src1;
                        break;
                    case RdnaOpcode::SLshlB32:
                        dst.constant = src0 << (src1 & 31u);
                        break;
                    case RdnaOpcode::SBfeU32:
                        dst.constant = scalarBfeU32(src0, src1);
                        break;
                    default:
                        dst.constant = src0 + src1;
                        break;
                    }
                } else {
                    clearScalarRange(sgprs, inst.destination, 1u);
                }
            }
        } else if (overwrites) {
            clearScalarRange(sgprs, inst.destination, overwrittenScalarDwords(inst, waveSize));
            clearScalarRange(sgprs, inst.destination2, overwrittenScalarDwords(inst, waveSize));
        }
        break;
    }
    if (format && isScalarOperand(inst.destination) && scalarSlot(inst.destination) < sgprs.size() &&
        sgprs[scalarSlot(inst.destination)].kind != SgprValueKind::Attribute) {
        sgprs[scalarSlot(inst.destination)] = *format;
    }
    if (!vectorLanes.empty()) {
        if (inst.op == RdnaOpcode::VMovreldB32 || inst.op == RdnaOpcode::VMovrelsdB32 || inst.op == RdnaOpcode::VMovrelsd2B32 || inst.op == RdnaOpcode::VSwaprelB32) {
            vectorLanes.clear();
        } else if (inst.op == RdnaOpcode::VSwapB32) {
            clearVectorLanes(vectorLanes, inst.destination.reg);
            clearVectorLanes(vectorLanes, inst.source0.reg);
        } else if (inst.op != RdnaOpcode::VWritelaneB32 && isVectorOperand(inst.destination)) {
            for (std::uint32_t i = 0u; i < embeddedFetchDstSize(inst) && inst.destination.reg + i < kVectorSlotCount; i++) {
                clearVectorLanes(vectorLanes, inst.destination.reg + i);
            }
        }
    }
}

// How many consecutive SGPRs a scalar operand of the instruction names, over-estimated where the
// decoder does not say (descriptor bases, 64-bit pairs, carry-ins): a register counted as read that
// is not only costs the driver's fold decision, never its correctness.
std::uint32_t scalarOperandWidth(const RdnaInstruction& inst, std::uint32_t operandIndex) {
    switch (inst.family) {
    case RdnaInstructionFamily::SMEM:
        if (operandIndex != 0u) return 1u;
        switch (inst.op) {
        case RdnaOpcode::SLoadDword:
        case RdnaOpcode::SLoadDwordx2:
        case RdnaOpcode::SLoadDwordx4:
        case RdnaOpcode::SLoadDwordx8:
        case RdnaOpcode::SLoadDwordx16:
            return 2u;
        default:
            return 4u;
        }
    case RdnaInstructionFamily::MUBUF:
    case RdnaInstructionFamily::MTBUF:
        return operandIndex == 1u ? 4u : 1u;
    case RdnaInstructionFamily::MIMG:
        return 8u;
    case RdnaInstructionFamily::FLAT:
        return 2u;
    case RdnaInstructionFamily::VOP2:
    case RdnaInstructionFamily::VOP3:
    case RdnaInstructionFamily::VOP3P:
        return inst.is64Bit || operandIndex == 2u ? 2u : 1u;
    default:
        return inst.is64Bit ? 2u : 1u;
    }
}

bool touchesSgpr(const RdnaInstruction& inst, std::uint32_t sgpr) {
    const std::array<const RdnaOperand*, 4> sources{&inst.source0, &inst.source1, &inst.source2, &inst.source3};
    for (std::uint32_t i = 0u; i < sources.size(); i++) {
        if (!isScalarOperand(*sources[i])) continue;
        const auto first = scalarSlot(*sources[i]);
        if (sgpr >= first && sgpr < first + scalarOperandWidth(inst, i)) return true;
    }
    if (isScalarOperand(inst.destination)) {
        const auto first = scalarSlot(inst.destination);
        if (sgpr >= first && sgpr < first + std::max(inst.is64Bit ? 2u : 1u, decodedDstSize(inst))) return true;
    }
    return false;
}

bool killsSgpr(const RdnaInstruction& inst, std::uint32_t sgpr) {
    if (!isScalarOperand(inst.destination)) return false;
    const auto first = scalarSlot(inst.destination);
    if (inst.family == RdnaInstructionFamily::SMEM && IsScalarMemoryAtomicOpcode(inst.op)) return inst.glc && sgpr >= first && sgpr < first + ScalarMemoryAtomicReturnDwords(inst.op);
    switch (inst.op) {
    case RdnaOpcode::SCmovB32:
    case RdnaOpcode::SCmovB64:
    case RdnaOpcode::SBitset0B32:
    case RdnaOpcode::SBitset0B64:
    case RdnaOpcode::SBitset1B32:
    case RdnaOpcode::SBitset1B64:
    case RdnaOpcode::SMovreldB32:
    case RdnaOpcode::SMovreldB64:
        return false;
    case RdnaOpcode::SMovkI32:
    case RdnaOpcode::VReadlaneB32:
    case RdnaOpcode::VReadfirstlaneB32:
        return sgpr == first;
    case RdnaOpcode::SLoadDword:
    case RdnaOpcode::SLoadDwordx2:
    case RdnaOpcode::SLoadDwordx4:
    case RdnaOpcode::SLoadDwordx8:
    case RdnaOpcode::SLoadDwordx16:
    case RdnaOpcode::SBufferLoadDword:
    case RdnaOpcode::SBufferLoadDwordx2:
    case RdnaOpcode::SBufferLoadDwordx4:
    case RdnaOpcode::SBufferLoadDwordx8:
    case RdnaOpcode::SBufferLoadDwordx16:
        return sgpr >= first && sgpr < first + decodedDstSize(inst);
    default:
        return (inst.family == RdnaInstructionFamily::SOP1 || inst.family == RdnaInstructionFamily::SOP2) && sgpr == first;
    }
}

bool isVectorAlu(const RdnaInstruction& inst) {
    switch (inst.family) {
    case RdnaInstructionFamily::VOP1:
    case RdnaInstructionFamily::VOP2:
    case RdnaInstructionFamily::VOP3:
    case RdnaInstructionFamily::VOP3P:
    case RdnaInstructionFamily::VOPC:
        return true;
    default:
        return false;
    }
}

bool isSequentialProgramControl(RdnaOpcode opcode) {
    switch (opcode) {
    case RdnaOpcode::SNop:
    case RdnaOpcode::SWaitcnt:
    case RdnaOpcode::SWaitcntDepctr:
    case RdnaOpcode::SSetprio:
    case RdnaOpcode::SSendmsg:
    case RdnaOpcode::SBarrier:
    case RdnaOpcode::SSleep:
    case RdnaOpcode::SClause:
    case RdnaOpcode::SInstPrefetch:
    case RdnaOpcode::SRoundMode:
    case RdnaOpcode::SDenormMode:
    case RdnaOpcode::SIcacheInv:
    case RdnaOpcode::STtracedata:
    case RdnaOpcode::SIncperflevel:
    case RdnaOpcode::SDecperflevel:
        return true;
    default:
        return false;
    }
}

bool leavesStraightLine(const RdnaInstruction& inst) {
    if (inst.op == RdnaOpcode::Unknown || inst.op == RdnaOpcode::SSetpcB64 || inst.op == RdnaOpcode::SRfeB64) return true;
    return inst.family == RdnaInstructionFamily::SOPP && !isSequentialProgramControl(inst.op);
}

bool readsSgprRange(const RdnaInstruction& inst, std::uint32_t first, std::uint32_t count) {
    const std::array<const RdnaOperand*, 4> sources{&inst.source0, &inst.source1, &inst.source2, &inst.source3};
    for (std::uint32_t i = 0u; i < sources.size(); i++) {
        if (!isScalarOperand(*sources[i])) continue;
        const auto slot = scalarSlot(*sources[i]);
        if (slot < first + count && first < slot + scalarOperandWidth(inst, i)) return true;
    }
    if (inst.family == RdnaInstructionFamily::SMEM && (IsScalarMemoryStoreOpcode(inst.op) || IsScalarMemoryAtomicOpcode(inst.op)) && isScalarOperand(inst.destination)) {
        const auto slot = scalarSlot(inst.destination);
        return slot < first + count && first < slot + ScalarMemoryDataDwords(inst.op);
    }
    return false;
}

bool readsVccImplicitly(const RdnaInstruction& inst) {
    switch (inst.op) {
    case RdnaOpcode::VCndmaskB32:
    case RdnaOpcode::VAddcU32:
    case RdnaOpcode::VSubCoCiU32:
    case RdnaOpcode::VSubrevCoCiU32:
        return !isScalarOperand(inst.source2);
    case RdnaOpcode::VDivFmasF32:
    case RdnaOpcode::VDivFmasF64:
        return true;
    default:
        return false;
    }
}

bool mayReachVgpr(const RdnaInstruction& inst, std::uint32_t reg) {
    switch (inst.family) {
    case RdnaInstructionFamily::SOP1:
    case RdnaInstructionFamily::SOP2:
    case RdnaInstructionFamily::SOPK:
    case RdnaInstructionFamily::SOPC:
    case RdnaInstructionFamily::SMEM:
    case RdnaInstructionFamily::SOPP:
        return leavesStraightLine(inst);
    default:
        break;
    }
    if (!isVectorAlu(inst)) return true;
    switch (inst.op) {
    case RdnaOpcode::VMovrelsB32:
    case RdnaOpcode::VMovreldB32:
    case RdnaOpcode::VMovrelsdB32:
    case RdnaOpcode::VMovrelsd2B32:
    case RdnaOpcode::VSwaprelB32:
        return true;
    default:
        break;
    }
    const std::array<const RdnaOperand*, 4> sources{&inst.source0, &inst.source1, &inst.source2, &inst.source3};
    for (std::uint32_t i = 0u; i < sources.size(); i++) {
        const auto width = inst.op == RdnaOpcode::VMqsadU32U8 && i == 2u ? 4u : 2u;
        if (isVectorOperand(*sources[i]) && reg >= sources[i]->reg && reg < sources[i]->reg + width) return true;
    }
    return isVectorOperand(inst.destination) && reg >= inst.destination.reg && reg < inst.destination.reg + embeddedFetchDstSize(inst);
}

bool writesExec(const RdnaInstruction& inst) {
    const auto exec = [](const RdnaOperand& operand) { return operand.kind == RdnaOperandKind::ExecLo || operand.kind == RdnaOperandKind::ExecHi; };
    if (exec(inst.destination) || exec(inst.destination2)) return true;
    switch (inst.op) {
    case RdnaOpcode::SAndSaveexecB32:
    case RdnaOpcode::SOrSaveexecB32:
    case RdnaOpcode::SXorSaveexecB32:
    case RdnaOpcode::SAndn2SaveexecB32:
    case RdnaOpcode::SOrn2SaveexecB32:
    case RdnaOpcode::SNandSaveexecB32:
    case RdnaOpcode::SNorSaveexecB32:
    case RdnaOpcode::SXnorSaveexecB32:
    case RdnaOpcode::SAndn1SaveexecB32:
    case RdnaOpcode::SOrn1SaveexecB32:
    case RdnaOpcode::SAndn1WrexecB32:
    case RdnaOpcode::SAndn2WrexecB32:
    case RdnaOpcode::SAndSaveexecB64:
    case RdnaOpcode::SOrSaveexecB64:
    case RdnaOpcode::SXorSaveexecB64:
    case RdnaOpcode::SAndn2SaveexecB64:
    case RdnaOpcode::SOrn2SaveexecB64:
    case RdnaOpcode::SNandSaveexecB64:
    case RdnaOpcode::SNorSaveexecB64:
    case RdnaOpcode::SXnorSaveexecB64:
    case RdnaOpcode::SAndn1SaveexecB64:
    case RdnaOpcode::SOrn1SaveexecB64:
    case RdnaOpcode::SAndn1WrexecB64:
    case RdnaOpcode::SAndn2WrexecB64:
    case RdnaOpcode::SSubvectorLoopBegin:
    case RdnaOpcode::SSubvectorLoopEnd:
        return true;
    default:
        return false;
    }
}

bool setsEntryLaneMask(const RdnaInstruction& inst, std::uint32_t waveSize) {
    if (inst.destination.kind != RdnaOperandKind::ExecLo) return false;
    const bool allOnes = inst.source0.kind == RdnaOperandKind::IntegerInlineConstant && inst.source0.signedVal == -1;
    const bool zero = inst.source1.kind == RdnaOperandKind::IntegerInlineConstant && inst.source1.signedVal == 0;
    switch (inst.op) {
    case RdnaOpcode::SMovB64:
        return allOnes;
    case RdnaOpcode::SMovB32:
        return waveSize == 32u && allOnes;
    case RdnaOpcode::SLshrB64:
        return allOnes && isScalarOperand(inst.source1);
    case RdnaOpcode::SBfmB64:
        return isScalarOperand(inst.source0) && zero;
    case RdnaOpcode::SLshrB32:
        return waveSize == 32u && allOnes && isScalarOperand(inst.source1);
    case RdnaOpcode::SBfmB32:
        return waveSize == 32u && isScalarOperand(inst.source0) && zero;
    default:
        return false;
    }
}

bool writesSgprMask(const RdnaInstruction& inst, std::uint32_t sgpr, std::uint32_t waveSize) {
    const auto covers = [&](const RdnaOperand& operand, std::uint32_t width) { return isScalarOperand(operand) && sgpr >= scalarSlot(operand) && sgpr < scalarSlot(operand) + width; };
    const std::uint32_t laneMask = waveSize == 64u ? 2u : 1u;
    if (covers(inst.destination2, laneMask)) return true;
    if (!isVectorAlu(inst)) return false;
    const bool laneRead = inst.op == RdnaOpcode::VReadlaneB32 || inst.op == RdnaOpcode::VReadfirstlaneB32;
    return covers(inst.destination, laneRead ? 1u : laneMask);
}

bool mayWriteSgpr(const RdnaInstruction& inst, std::uint32_t sgpr, std::uint32_t waveSize) {
    if (inst.op == RdnaOpcode::SMovreldB32 || inst.op == RdnaOpcode::SMovreldB64 || inst.op == RdnaOpcode::SMovrelsd2B32) return true;
    if (writesSgprMask(inst, sgpr, waveSize)) return true;
    if (isVectorAlu(inst) || !isScalarOperand(inst.destination)) return false;
    const auto first = scalarSlot(inst.destination);
    const bool timer = inst.op == RdnaOpcode::SMemtime || inst.op == RdnaOpcode::SMemrealtime;
    return sgpr >= first && sgpr < first + std::max(timer || inst.is64Bit ? 2u : 1u, decodedDstSize(inst));
}

bool holdsLoadedDescriptor(const ScalarBank& sgprs, std::uint32_t slot) {
    if (slot + 3u >= sgprs.size()) return false;
    const auto& first = sgprs[slot];
    for (std::uint32_t i = 0u; i < 4u; i++) {
        const auto& word = sgprs[slot + i];
        if (word.kind != SgprValueKind::Buffer || word.loadPcs != first.loadPcs || word.dword != first.dword + i) return false;
    }
    return true;
}

bool isProvenancePrefix(const std::vector<std::uint32_t>& prefix, const std::vector<std::uint32_t>& longer) {
    return prefix.size() <= longer.size() && std::equal(prefix.begin(), prefix.end(), longer.begin());
}

std::optional<SgprValue> formatWord(const ScalarBank& sgprs, const RdnaInstruction& inst) {
    switch (inst.op) {
    case RdnaOpcode::SAndB32:
    case RdnaOpcode::SOrB32:
    case RdnaOpcode::SLshlB32:
    case RdnaOpcode::SBfeU32:
    case RdnaOpcode::SLshl4AddU32:
    case RdnaOpcode::SBfeU64:
        break;
    default:
        return std::nullopt;
    }
    std::optional<SgprValue> result;
    const auto absorb = [&](const SgprValue& value, bool attributeWord) {
        if (value.attributeId < 0 || value.loadPcs.empty()) return false;
        if (!result) {
            result = SgprValue{};
            result->kind = SgprValueKind::FormatWord;
            result->attributeId = value.attributeId;
            result->dword = attributeWord ? 1u : 0u;
            result->loadPcs = value.loadPcs;
            return true;
        }
        if (result->attributeId != value.attributeId) return false;
        if (isProvenancePrefix(result->loadPcs, value.loadPcs)) {
            result->loadPcs = value.loadPcs;
        } else if (!isProvenancePrefix(value.loadPcs, result->loadPcs)) {
            return false;
        }
        if (attributeWord) result->dword = 1u;
        return true;
    };
    const auto absorbSlot = [&](std::uint32_t slot) {
        if (slot >= sgprs.size()) return false;
        const auto& value = sgprs[slot];
        switch (value.kind) {
        case SgprValueKind::Constant:
            return true;
        case SgprValueKind::Attribute:
            return absorb(value, true);
        case SgprValueKind::Buffer:
            return value.dword == 3u && absorb(value, false);
        case SgprValueKind::FormatWord:
            return absorb(value, value.dword != 0u);
        default:
            return false;
        }
    };
    const auto absorbOperand = [&](const RdnaOperand& operand) {
        std::uint32_t constant = 0u;
        if (tryConstantOperand(sgprs, operand, constant)) return true;
        return isScalarOperand(operand) && absorbSlot(scalarSlot(operand));
    };
    const std::array<const RdnaOperand*, 2> sources{&inst.source0, &inst.source1};
    for (std::size_t i = 0u; i < sources.size(); i++) {
        const auto& source = *sources[i];
        if (inst.op == RdnaOpcode::SBfeU64 && i == 0u && isScalarOperand(source)) {
            const auto slot = scalarSlot(source);
            if (!absorbSlot(slot) || !absorbSlot(slot + 1u)) return std::nullopt;
            continue;
        }
        if (!absorbOperand(source)) return std::nullopt;
    }
    return result;
}

bool isWord3VFormatSelect(const ScalarBank& sgprs, const RdnaInstruction& inst) {
    if (inst.op != RdnaOpcode::SCselectB32 || inst.destination.kind != RdnaOperandKind::ScalarRegister) return false;
    const auto dst = inst.destination.reg;
    if (dst < 3u || dst >= sgprs.size()) return false;
    const auto base = dst - 3u;
    if (!holdsLoadedDescriptor(sgprs, base) || sgprs[base].dword != 0u) return false;
    const auto& loaded = sgprs[dst];
    const std::array<const RdnaOperand*, 2> sources{&inst.source0, &inst.source1};
    bool hasLoadedWord = false;
    bool hasAttributeDerivation = false;
    for (const auto* source : sources) {
        if (!isScalarOperand(*source)) continue;
        const auto slot = scalarSlot(*source);
        if (slot >= sgprs.size()) continue;
        const auto& value = sgprs[slot];
        if (value.kind == SgprValueKind::Buffer && value.attributeId == loaded.attributeId &&
            value.dword == 3u && value.loadPcs == loaded.loadPcs) {
            hasLoadedWord = true;
        } else if (value.attributeId == loaded.attributeId &&
                   (value.kind == SgprValueKind::Attribute || (value.kind == SgprValueKind::FormatWord && value.dword != 0u)) &&
                   isProvenancePrefix(value.loadPcs, loaded.loadPcs)) {
            hasAttributeDerivation = true;
        }
    }
    return hasLoadedWord && hasAttributeDerivation;
}

bool carryObserved(const RdnaProgram& program, std::size_t addIndex, std::uint32_t waveSize) {
    const auto& add = program.instructions[addIndex];
    if (add.op == RdnaOpcode::VAddNcU32) return false;
    if (add.op == RdnaOpcode::VSadU32) return false;
    if (add.destination2.kind == RdnaOperandKind::None || add.destination2.kind == RdnaOperandKind::Null) return false;
    if (!isScalarOperand(add.destination2)) return true;
    const auto first = scalarSlot(add.destination2);
    const std::uint32_t count = waveSize == 64u ? 2u : 1u;
    for (std::size_t index = addIndex + 1u; index < program.instructions.size(); index++) {
        const auto& inst = program.instructions[index];
        if (inst.op == RdnaOpcode::SEndpgm) return false;
        if (leavesStraightLine(inst) || readsSgprRange(inst, first, count) || (first == kVccLoSlot && readsVccImplicitly(inst))) return true;
        const bool laneMask = isVectorAlu(inst) && inst.op != RdnaOpcode::VReadlaneB32 && inst.op != RdnaOpcode::VReadfirstlaneB32;
        const auto rewrites = [&](const RdnaOperand& operand) { return isScalarOperand(operand) && scalarSlot(operand) == first && (count == 1u || laneMask); };
        if (rewrites(inst.destination) || rewrites(inst.destination2)) return false;
    }
    return false;
}

struct EmbeddedIndexOrigin {
    bool vertex = false;
    bool instance = false;
    std::int32_t vertexOffset = -1;
    std::int32_t instanceOffset = -1;
};

struct EmbeddedProvenanceState {
    std::array<bool, kScalarSlotCount> initialUserData{};
    std::array<EmbeddedIndexOrigin, kVectorSlotCount> origins{};
    ScalarBank scalars{};
    VectorLaneMap lanes;
    bool entryLaneMaskOpen = true;
};

bool sameEmbeddedIndexOrigin(const EmbeddedIndexOrigin& a, const EmbeddedIndexOrigin& b) {
    return a.vertex == b.vertex && a.instance == b.instance && a.vertexOffset == b.vertexOffset && a.instanceOffset == b.instanceOffset;
}

bool sameSgprValue(const SgprValue& a, const SgprValue& b) {
    return a.kind == b.kind && a.attributeId == b.attributeId && a.constant == b.constant && a.dword == b.dword && a.loadPcs == b.loadPcs;
}

EmbeddedProvenanceState mergeProvenanceState(const EmbeddedProvenanceState& a, const EmbeddedProvenanceState& b) {
    EmbeddedProvenanceState merged;
    for (std::uint32_t i = 0u; i < kScalarSlotCount; i++) {
        merged.initialUserData[i] = a.initialUserData[i] && b.initialUserData[i];
        if (sameSgprValue(a.scalars[i], b.scalars[i])) merged.scalars[i] = a.scalars[i];
    }
    for (std::uint32_t i = 0u; i < kVectorSlotCount; i++) {
        if (sameEmbeddedIndexOrigin(a.origins[i], b.origins[i])) merged.origins[i] = a.origins[i];
    }
    for (const auto& lane : a.lanes) {
        const auto found = b.lanes.find(lane.first);
        if (found != b.lanes.end() && sameSgprValue(lane.second, found->second)) merged.lanes.emplace(lane.first, lane.second);
    }
    merged.entryLaneMaskOpen = a.entryLaneMaskOpen && b.entryLaneMaskOpen;
    return merged;
}

bool sameProvenanceState(const EmbeddedProvenanceState& a, const EmbeddedProvenanceState& b) {
    if (a.entryLaneMaskOpen != b.entryLaneMaskOpen || a.initialUserData != b.initialUserData) return false;
    for (std::uint32_t i = 0u; i < kScalarSlotCount; i++) {
        if (!sameSgprValue(a.scalars[i], b.scalars[i])) return false;
    }
    for (std::uint32_t i = 0u; i < kVectorSlotCount; i++) {
        if (!sameEmbeddedIndexOrigin(a.origins[i], b.origins[i])) return false;
    }
    if (a.lanes.size() != b.lanes.size()) return false;
    for (const auto& lane : a.lanes) {
        const auto found = b.lanes.find(lane.first);
        if (found == b.lanes.end() || !sameSgprValue(lane.second, found->second)) return false;
    }
    return true;
}

void poisonProvenanceState(EmbeddedProvenanceState& state) {
    state.initialUserData.fill(false);
    state.origins.fill(EmbeddedIndexOrigin{});
    state.scalars.fill(SgprValue{});
    state.lanes.clear();
    state.entryLaneMaskOpen = false;
}

void invalidateExecDependentState(EmbeddedProvenanceState& state) {
    for (auto& origin : state.origins) {
        if ((origin.vertex && origin.instance) || origin.vertexOffset >= 0 || origin.instanceOffset >= 0) {
            origin = EmbeddedIndexOrigin{};
        }
    }
    state.entryLaneMaskOpen = false;
}

bool hasInitialEmbeddedIndices(const RdnaProgram& program, EmbeddedFetchPlan& plan, std::uint32_t attribSlot, std::uint32_t bufferSlot, std::uint32_t userDataBaseRegister, std::uint32_t userDataCount, std::uint32_t waveSize, bool trackVectorLanes, const std::vector<std::uint32_t>& vertexAddPcs, const std::vector<std::uint32_t>& instanceAddPcs) {
    if (plan.loads.empty()) return true;
    if (plan.vertexOffsetConflict || plan.instanceOffsetConflict) return false;
    const auto lastLoad = std::max_element(plan.loads.begin(), plan.loads.end(), [](const auto& a, const auto& b) { return a.programCounter < b.programCounter; })->programCounter;
    std::map<std::uint32_t, std::size_t> instructionByPc;
    for (std::size_t i = 0u; i < program.instructions.size(); i++) instructionByPc.emplace(program.instructions[i].programCounter, i);
    for (const auto& inst : program.instructions) {
        if (inst.op == RdnaOpcode::SSetpcB64 || inst.op == RdnaOpcode::SSwappcB64 || inst.op == RdnaOpcode::SCallB64 || inst.op == RdnaOpcode::SRfeB64 || inst.op == RdnaOpcode::Unknown || inst.op == RdnaOpcode::Invalid) return false;
        if (IsDirectBranchOpcode(inst.op) && inst.branchTarget <= lastLoad && instructionByPc.find(inst.branchTarget) == instructionByPc.end()) return false;
    }
    EmbeddedProvenanceState initial;
    for (std::uint32_t reg = userDataBaseRegister; reg < initial.initialUserData.size() && reg - userDataBaseRegister < userDataCount; reg++) initial.initialUserData[reg] = true;
    initial.origins[kVertexIndexVgpr].vertex = true;
    initial.origins[kInstanceIndexVgpr].instance = true;
    initial.scalars[attribSlot].kind = SgprValueKind::AttributeTable;
    initial.scalars[attribSlot + 1u].kind = SgprValueKind::AttributeTable;
    initial.scalars[bufferSlot].kind = SgprValueKind::BufferTable;
    initial.scalars[bufferSlot + 1u].kind = SgprValueKind::BufferTable;
    initial.entryLaneMaskOpen = true;
    std::map<std::uint32_t, EmbeddedProvenanceState> entryStates;
    if (!program.instructions.empty()) entryStates.emplace(program.instructions.front().programCounter, initial);
    std::map<std::uint32_t, std::size_t> loadByPc;
    for (std::size_t i = 0u; i < plan.loads.size(); i++) loadByPc.emplace(plan.loads[i].programCounter, i);
    bool changed = true;
    const auto propagate = [&](std::uint32_t targetPc, const EmbeddedProvenanceState& state) {
        const auto found = entryStates.find(targetPc);
        if (found == entryStates.end()) {
            entryStates.emplace(targetPc, state);
            changed = true;
            return;
        }
        auto merged = mergeProvenanceState(found->second, state);
        if (!sameProvenanceState(merged, found->second)) {
            found->second = std::move(merged);
            changed = true;
        }
    };
    const auto unmodified = [](const RdnaOperand& operand) {
        return !operand.clamp && !operand.negate && !operand.negateHi && !operand.absolute && !operand.opSel && !operand.opSelHi && !operand.dpp && !operand.dpp8 && !operand.explicitSdwaDst && !operand.sdwaSext && operand.sdwaSel == 6u && operand.omod == 0u;
    };
    const auto originTracked = [](const EmbeddedIndexOrigin& origin) {
        return origin.vertex || origin.instance || origin.vertexOffset >= 0 || origin.instanceOffset >= 0;
    };
    const auto operandTouchesOrigin = [&](const EmbeddedProvenanceState& state, const RdnaOperand& operand, std::uint32_t width) {
        if (!isVectorOperand(operand)) return false;
        for (std::uint32_t i = 0u; i < width && operand.reg + i < state.origins.size(); i++) {
            if (originTracked(state.origins[operand.reg + i])) return true;
        }
        return false;
    };
    const auto instructionTouchesOrigin = [&](const EmbeddedProvenanceState& state, const RdnaInstruction& inst) {
        if (operandTouchesOrigin(state, inst.destination, embeddedFetchDstSize(inst)) || operandTouchesOrigin(state, inst.destination2, 2u)) return true;
        if (operandTouchesOrigin(state, inst.source0, 2u) || operandTouchesOrigin(state, inst.source1, 2u) || operandTouchesOrigin(state, inst.source3, 2u)) return true;
        return operandTouchesOrigin(state, inst.source2, inst.op == RdnaOpcode::VMqsadU32U8 ? 4u : 2u);
    };
    while (changed) {
        changed = false;
        for (std::size_t i = 0u; i < program.instructions.size(); i++) {
            const auto& inst = program.instructions[i];
            const auto found = entryStates.find(inst.programCounter);
            if (found == entryStates.end()) continue;
            auto state = found->second;
            const bool hasNext = i + 1u < program.instructions.size();
            const std::uint32_t nextPc = hasNext ? program.instructions[i + 1u].programCounter : 0u;
            if (inst.op == RdnaOpcode::SEndpgm || inst.op == RdnaOpcode::SCodeEnd) continue;
            if (IsDirectBranchOpcode(inst.op)) {
                if (inst.op == RdnaOpcode::SSubvectorLoopBegin || inst.op == RdnaOpcode::SSubvectorLoopEnd) {
                    poisonProvenanceState(state);
                    if (hasNext) propagate(nextPc, state);
                    continue;
                }
                if (instructionByPc.find(inst.branchTarget) != instructionByPc.end()) propagate(inst.branchTarget, state);
                if (inst.op != RdnaOpcode::SBranch && hasNext) propagate(nextPc, state);
                continue;
            }
            if (leavesStraightLine(inst)) {
                poisonProvenanceState(state);
                if (hasNext) propagate(nextPc, state);
                continue;
            }
            const bool vertexAdd = std::find(vertexAddPcs.begin(), vertexAddPcs.end(), inst.programCounter) != vertexAddPcs.end();
            const bool instanceAdd = std::find(instanceAddPcs.begin(), instanceAddPcs.end(), inst.programCounter) != instanceAddPcs.end();
            const bool plannedLoad = loadByPc.find(inst.programCounter) != loadByPc.end();
            if (writesExec(inst) && !(state.entryLaneMaskOpen && setsEntryLaneMask(inst, waveSize))) {
                if (state.entryLaneMaskOpen) state.initialUserData.fill(false);
                invalidateExecDependentState(state);
            }
            if (vertexAdd || instanceAdd || plannedLoad || instructionTouchesOrigin(state, inst)) state.entryLaneMaskOpen = false;
            if (hasStatusResult(inst)) poisonProvenanceState(state);
            std::uint32_t sadZero = 0u;
            const bool sadZeroConstant = inst.op != RdnaOpcode::VSadU32 || (tryConstantOperand(state.scalars, inst.source1, sadZero) && sadZero == 0u);
            EmbeddedIndexOrigin next;
            if ((vertexAdd || instanceAdd) && sadZeroConstant && isVectorOperand(inst.destination) && inst.destination.reg < state.origins.size() && isScalarOperand(inst.source0) && scalarSlot(inst.source0) < state.initialUserData.size() && state.initialUserData[scalarSlot(inst.source0)] && !inst.clampResult && unmodified(inst.destination) && unmodified(inst.source0) && unmodified(inst.source1) && unmodified(inst.source2)) {
                const auto& previous = state.origins[inst.destination.reg];
                if (vertexAdd && inst.destination.reg == kVertexIndexVgpr && previous.vertex && !previous.instance && previous.vertexOffset == -1) {
                    next = previous;
                    next.vertexOffset = static_cast<std::int32_t>(scalarSlot(inst.source0));
                }
                if (instanceAdd && inst.destination.reg == kInstanceIndexVgpr && previous.instance && !previous.vertex && previous.instanceOffset == -1) {
                    next = previous;
                    next.instanceOffset = static_cast<std::int32_t>(scalarSlot(inst.source0));
                }
            } else if (inst.op == RdnaOpcode::VCndmaskB32 && isVectorOperand(inst.source0) && inst.source0.reg == kInstanceIndexVgpr && isVectorOperand(inst.source1) && inst.source1.reg == kVertexIndexVgpr && !inst.clampResult && unmodified(inst.destination) && unmodified(inst.source0) && unmodified(inst.source1)) {
                const auto& vertex = state.origins[kVertexIndexVgpr];
                const auto& instance = state.origins[kInstanceIndexVgpr];
                if (vertex.vertex && !vertex.instance && instance.instance && !instance.vertex) next = EmbeddedIndexOrigin{true, true, vertex.vertexOffset, instance.instanceOffset};
            }
            if (inst.op == RdnaOpcode::SMovreldB32 || inst.op == RdnaOpcode::SMovreldB64 || inst.op == RdnaOpcode::SMovrelsd2B32) state.initialUserData.fill(false);
            const auto invalidateScalar = [&](const RdnaOperand& destination, std::uint32_t width) {
                if (!isScalarOperand(destination)) return;
                const auto first = scalarSlot(destination);
                for (std::uint32_t j = 0u; j < width && first + j < state.initialUserData.size(); j++) state.initialUserData[first + j] = false;
            };
            invalidateScalar(inst.destination, overwrittenScalarDwords(inst, waveSize));
            invalidateScalar(inst.destination2, overwrittenScalarDwords(inst, waveSize));
            const auto invalidateVector = [&](const RdnaOperand& destination, std::uint32_t width) {
                if (!isVectorOperand(destination)) return;
                for (std::uint32_t j = 0u; j < width && destination.reg + j < state.origins.size(); j++) state.origins[destination.reg + j] = EmbeddedIndexOrigin{};
            };
            if (inst.op == RdnaOpcode::VMovreldB32 || inst.op == RdnaOpcode::VMovrelsdB32 || inst.op == RdnaOpcode::VMovrelsd2B32 || inst.op == RdnaOpcode::VSwaprelB32) state.origins.fill(EmbeddedIndexOrigin{});
            invalidateVector(inst.destination, embeddedFetchDstSize(inst));
            invalidateVector(inst.destination2, 2u);
            if (inst.op == RdnaOpcode::VSwapB32) invalidateVector(inst.source0, 1u);
            if (isVectorOperand(inst.destination) && inst.destination.reg < state.origins.size()) state.origins[inst.destination.reg] = next;
            applyScalarState(state.scalars, inst, waveSize, trackVectorLanes, state.lanes);
            if (hasNext) propagate(nextPc, state);
        }
    }
    std::vector<EmbeddedFetchLoad> keptLoads;
    for (std::size_t i = 0u; i < plan.loads.size(); i++) {
        const auto found = entryStates.find(plan.loads[i].programCounter);
        if (found == entryStates.end()) continue;
        const auto instIt = instructionByPc.find(plan.loads[i].programCounter);
        if (instIt == instructionByPc.end()) continue;
        const auto& state = found->second;
        const auto& inst = program.instructions[instIt->second];
        if (hasStatusResult(inst)) continue;
        bool matches = isVectorOperand(inst.source0) && inst.source0.reg < state.origins.size();
        if (matches) {
            const auto& origin = state.origins[inst.source0.reg];
            matches = origin.vertex && origin.instance && origin.vertexOffset == plan.vertexOffsetSgpr && origin.instanceOffset == plan.instanceOffsetSgpr;
        }
        if (matches) {
            const auto& expected = plan.loads[i];
            if (!isScalarOperand(inst.source1)) {
                matches = false;
            } else {
                const auto slot = scalarSlot(inst.source1);
                matches = slot < state.scalars.size() && holdsLoadedDescriptor(state.scalars, slot) && state.scalars[slot].attributeId == expected.attributeId && state.scalars[slot].loadPcs == expected.prologLoads;
            }
        }
        if (matches) keptLoads.push_back(plan.loads[i]);
    }
    if (keptLoads.empty()) return false;
    plan.loads = std::move(keptLoads);
    return true;
}
}

EmbeddedFetchPlan EmbeddedVertexFetchAnalyzer::Analyze(const RdnaProgram& program, std::uint32_t attributeTableRegister, std::uint32_t bufferTableRegister, std::uint32_t userDataBaseRegister, std::uint32_t userDataCount, std::uint32_t waveSize) const {
    if (waveSize != 32u && waveSize != 64u) {
        throw std::runtime_error("unsupported wave size for embedded vertex fetch analysis");
    }
    const std::uint32_t attribSlot = attributeTableRegister + kEmbeddedFetchRegisterShift;
    const std::uint32_t bufferSlot = bufferTableRegister + kEmbeddedFetchRegisterShift;
    if (attribSlot + 1u >= kScalarSlotCount || bufferSlot + 1u >= kScalarSlotCount) {
        throw std::runtime_error("embedded vertex fetch register out of range");
    }

    EmbeddedFetchPlan plan;
    ScalarBank sgprs{};
    std::array<bool, kVectorSlotCount> vgprIsIndex{};
    VectorLaneMap vectorLanes;
    const bool trackVectorLanes = std::none_of(program.instructions.begin(), program.instructions.end(), [](const RdnaInstruction& inst) {
        return IsDirectBranchOpcode(inst.op) || inst.op == RdnaOpcode::SSetpcB64;
    });

    sgprs[attribSlot].kind = SgprValueKind::AttributeTable;
    sgprs[attribSlot + 1u].kind = SgprValueKind::AttributeTable;
    sgprs[bufferSlot].kind = SgprValueKind::BufferTable;
    sgprs[bufferSlot + 1u].kind = SgprValueKind::BufferTable;

    std::int32_t vertexOffsetCandidate = -1;
    std::int32_t instanceOffsetCandidate = -1;
    bool vertexOffsetConflict = false;
    bool instanceOffsetConflict = false;
    std::vector<std::uint32_t> vertexAddPcs;
    std::vector<std::uint32_t> instanceAddPcs;
    bool unsafeOffsetAdd = false;

    for (const auto& inst : program.instructions) {
        const bool vertexIndexAccumulator = isVectorOperand(inst.destination) && (inst.destination.reg == 0u || (userDataBaseRegister == 8u && inst.destination.reg == kVertexIndexVgpr));
        const bool instanceIndexAccumulator = isVectorOperand(inst.destination) && (inst.destination.reg == (userDataBaseRegister == 8u ? kInstanceIndexVgpr : 3u));
        std::uint32_t sadZero = 0u;
        const bool plainNoCarryAdd = inst.op == RdnaOpcode::VAddNcU32 && inst.family == RdnaInstructionFamily::VOP2 && inst.wordCount == 1u;
        const bool indexOffsetAdd = (vertexIndexAccumulator || instanceIndexAccumulator) && isScalarOperand(inst.source0) &&
            (((inst.op == RdnaOpcode::VAddI32 || plainNoCarryAdd) && isVectorOperand(inst.source1) && inst.source1.reg == inst.destination.reg) ||
             (userDataBaseRegister == 8u && (inst.destination.reg == kVertexIndexVgpr || inst.destination.reg == kInstanceIndexVgpr) &&
              inst.op == RdnaOpcode::VSadU32 && isVectorOperand(inst.source2) && inst.source2.reg == inst.destination.reg &&
              tryConstantOperand(sgprs, inst.source1, sadZero) && sadZero == 0u));
        if (plan.loads.empty() && indexOffsetAdd) {
            const auto reg = scalarSlot(inst.source0);
            if (reg >= userDataBaseRegister && reg - userDataBaseRegister < userDataCount) {
                if (std::any_of(program.instructions.data(), &inst, [&](const RdnaInstruction& earlier) { return mayWriteSgpr(earlier, reg, waveSize); })) unsafeOffsetAdd = true;
                auto& candidate = vertexIndexAccumulator ? vertexOffsetCandidate : instanceOffsetCandidate;
                auto& conflict = vertexIndexAccumulator ? vertexOffsetConflict : instanceOffsetConflict;
                if (candidate >= 0 && candidate != static_cast<std::int32_t>(reg)) {
                    conflict = true;
                } else {
                    candidate = static_cast<std::int32_t>(reg);
                }
                (vertexIndexAccumulator ? vertexAddPcs : instanceAddPcs).push_back(inst.programCounter);
            }
        }
        if (inst.op == RdnaOpcode::VWritelaneB32 && isVectorOperand(inst.destination) && inst.destination.reg < vgprIsIndex.size()) {
            vgprIsIndex[inst.destination.reg] = false;
        }
        if (inst.op == RdnaOpcode::VCndmaskB32 && isVectorOperand(inst.destination) && inst.destination.reg < vgprIsIndex.size() && isVectorOperand(inst.source0) && inst.source0.reg == kInstanceIndexVgpr && isVectorOperand(inst.source1) && inst.source1.reg == kVertexIndexVgpr) {
            vgprIsIndex[inst.destination.reg] = true;
        }
        if (isFormattedBufferLoad(inst.op) && isVectorOperand(inst.source0) && inst.source0.reg < vgprIsIndex.size() && vgprIsIndex[inst.source0.reg] && isScalarOperand(inst.source1) && holdsLoadedDescriptor(sgprs, scalarSlot(inst.source1))) {
            const auto& buffer = sgprs[scalarSlot(inst.source1)];
            if (plan.loads.empty()) {
                if (!vertexOffsetConflict) {
                    plan.vertexOffsetSgpr = vertexOffsetCandidate;
                }
                if (!instanceOffsetConflict) {
                    plan.instanceOffsetSgpr = instanceOffsetCandidate;
                }
            }
            auto& load = plan.loads.emplace_back();
            load.programCounter = inst.programCounter;
            load.attributeId = buffer.attributeId;
            load.componentCount = decodedDstSize(inst);
            load.prologLoads = buffer.loadPcs;
        }
        applyScalarState(sgprs, inst, waveSize, trackVectorLanes, vectorLanes);
    }

    if (unsafeOffsetAdd && !plan.loads.empty()) return EmbeddedFetchPlan{};
    plan.vertexOffsetConflict = vertexOffsetConflict;
    plan.instanceOffsetConflict = instanceOffsetConflict;
    const auto shared = [&](std::int32_t sgpr, const std::vector<std::uint32_t>& addPcs) {
        if (sgpr < 0) return false;
        const auto reg = static_cast<std::uint32_t>(sgpr);
        const auto isAdd = [&](const RdnaInstruction& inst) { return std::find(addPcs.begin(), addPcs.end(), inst.programCounter) != addPcs.end(); };
        const auto loopsBack = [&](std::size_t from, std::uint32_t pc) {
            for (std::size_t i = from; i < program.instructions.size(); i++) {
                const auto& inst = program.instructions[i];
                if (IsDirectBranchOpcode(inst.op) && inst.branchTarget <= pc) return true;
                if (inst.op != RdnaOpcode::SEndpgm && !IsDirectBranchOpcode(inst.op) && leavesStraightLine(inst)) return true;
            }
            return false;
        };
        std::uint32_t skippedUntil = 0u;
        for (std::size_t i = 0; i < program.instructions.size(); i++) {
            const auto& inst = program.instructions[i];
            if (isAdd(inst)) continue;
            if (inst.op == RdnaOpcode::SMovrelsB32 || inst.op == RdnaOpcode::SMovrelsB64 || inst.op == RdnaOpcode::SMovrelsd2B32 || inst.op == RdnaOpcode::SMovreldB32 || inst.op == RdnaOpcode::SMovreldB64) return true;
            if (readsSgprRange(inst, reg, 1u)) return true;
            if (killsSgpr(inst, reg)) {
                if (inst.programCounter < skippedUntil) continue;
                return std::any_of(addPcs.begin(), addPcs.end(), [&](std::uint32_t pc) { return pc > inst.programCounter; }) || loopsBack(i + 1u, inst.programCounter);
            }
            if (touchesSgpr(inst, reg)) return true;
            if (IsDirectBranchOpcode(inst.op)) {
                if (inst.branchTarget <= inst.programCounter) break;
                skippedUntil = std::max(skippedUntil, inst.branchTarget);
                continue;
            }
            if (inst.op == RdnaOpcode::SEndpgm) {
                if (inst.programCounter >= skippedUntil) return false;
                continue;
            }
            if (leavesStraightLine(inst)) break;
        }
        for (const auto& inst : program.instructions) {
            if (isAdd(inst)) continue;
            if (touchesSgpr(inst, reg)) return true;
        }
        return false;
    };
    plan.vertexOffsetShared = shared(plan.vertexOffsetSgpr, vertexAddPcs);
    plan.instanceOffsetShared = shared(plan.instanceOffsetSgpr, instanceAddPcs);
    const bool relativeScalarAccess = std::any_of(program.instructions.begin(), program.instructions.end(), [](const RdnaInstruction& inst) {
        return inst.op == RdnaOpcode::SMovrelsB32 || inst.op == RdnaOpcode::SMovrelsB64 || inst.op == RdnaOpcode::SMovrelsd2B32 || inst.op == RdnaOpcode::SMovreldB32 || inst.op == RdnaOpcode::SMovreldB64;
    });
    const auto observed = [&](std::int32_t sgpr, const std::vector<std::uint32_t>& addPcs, std::uint32_t indexVgpr) {
        if (sgpr < 0) return false;
        if (addPcs.size() != 1u || relativeScalarAccess) return true;
        const auto add = std::find_if(program.instructions.begin(), program.instructions.end(), [&](const RdnaInstruction& inst) { return inst.programCounter == addPcs.front(); });
        if (add == program.instructions.end() || add->destination.reg != indexVgpr || add->destination.clamp || add->clampResult) return true;
        if (std::any_of(program.instructions.begin(), program.instructions.end(), [&](const RdnaInstruction& inst) { return inst.programCounter != add->programCounter && writesSgprMask(inst, static_cast<std::uint32_t>(sgpr), waveSize); })) return true;
        const auto reg = add->destination.reg;
        if (std::any_of(program.instructions.begin(), add, [&](const RdnaInstruction& inst) { return (writesExec(inst) && !setsEntryLaneMask(inst, waveSize)) || mayReachVgpr(inst, reg); })) return true;
        return carryObserved(program, static_cast<std::size_t>(add - program.instructions.begin()), waveSize);
    };
    plan.vertexIndexObserved = observed(plan.vertexOffsetSgpr, vertexAddPcs, kVertexIndexVgpr);
    plan.instanceIndexObserved = observed(plan.instanceOffsetSgpr, instanceAddPcs, kInstanceIndexVgpr);

    if (!hasInitialEmbeddedIndices(program, plan, attribSlot, bufferSlot, userDataBaseRegister, userDataCount, waveSize, trackVectorLanes, vertexAddPcs, instanceAddPcs)) return {};
    return plan;
}

}
