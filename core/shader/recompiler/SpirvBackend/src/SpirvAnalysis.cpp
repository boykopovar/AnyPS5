#include "SpirvBackend/SpirvAnalysis.hpp"
#include "RdnaDecoder/RdnaInstruction.hpp"
#include <algorithm>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {

namespace {

bool ReadsNeighbourLanes(const IrProgram& program, const IrValue& inst) {
    switch (inst.Opcode()) {
    case IrOpcode::ImageQueryLod:
    case IrOpcode::DppMoveU32:
    case IrOpcode::DppUpdateU32:
    case IrOpcode::SwizzleU32:
    case IrOpcode::BpermuteU32:
    case IrOpcode::PermuteU32:
    case IrOpcode::HalfSwapU32:
    case IrOpcode::Permlane16U32:
    case IrOpcode::ReadLane:
    case IrOpcode::ReadFirstLane:
    case IrOpcode::Ballot:
    case IrOpcode::WqmU64:
        return true;
    case IrOpcode::ImageSampleImplicitLod:
    case IrOpcode::ImageSampleRaw: {
        const auto flags = program.Resources().memoryInfo.at(inst.Flags<MemoryFlags>().index).imageSampleFlags;
        return (flags & (RdnaImageSampleFlagDerivative | RdnaImageSampleFlagLod | RdnaImageSampleFlagLevelZero)) == 0u;
    }
    default:
        return false;
    }
}

bool ReadsOffsetBarycentric(const IrValue& inst) {
    if (inst.Opcode() != IrOpcode::GetBuiltin) return false;
    const auto* kind = inst.Argument(0)->Resolve();
    if (kind == nullptr || !kind->HasImmediate()) return false;
    const auto input = static_cast<StageInputKind>(kind->ImmediateU32());
    return BarycentricInputOf(input) != input;
}

bool UniformSource(const IrValue& value) {
    switch (value.Opcode()) {
    case IrOpcode::Ballot:
    case IrOpcode::ReadFirstLane:
    case IrOpcode::ReadLane:
    case IrOpcode::GetUserData:
    case IrOpcode::GetShaderBase:
    case IrOpcode::ReadConst:
    case IrOpcode::ReadConstBuffer:
    case IrOpcode::MeshDrawParameter:
    case IrOpcode::MeshArgument:
    case IrOpcode::GetSrtResource:
    case IrOpcode::GetBufferResource:
    case IrOpcode::GetAddressResource:
    case IrOpcode::GetScratchResource:
    case IrOpcode::GetImageResource:
    case IrOpcode::GetSamplerResource:
        return true;
    default:
        return false;
    }
}

bool LaneSource(const IrProgram& program, const IrValue& value) {
    switch (value.Opcode()) {
    case IrOpcode::LaneId:
    case IrOpcode::GetAttribute:
    case IrOpcode::GetInterpolationParameter:
    case IrOpcode::GetInterpolationParameterF16:
    case IrOpcode::GetTessellationAttribute:
    case IrOpcode::DppMoveU32:
    case IrOpcode::DppUpdateU32:
    case IrOpcode::Permlane16U32:
    case IrOpcode::PermuteU32:
    case IrOpcode::BpermuteU32:
    case IrOpcode::HalfSwapU32:
    case IrOpcode::SwizzleU32:
    case IrOpcode::WriteLane:
    case IrOpcode::DataAppend:
    case IrOpcode::DataConsume:
    case IrOpcode::LoadVectorWindow:
    case IrOpcode::LoadSplitState:
    case IrOpcode::DataOrderedCount:
    case IrOpcode::DataOrderedSwap:
        return true;
    case IrOpcode::GetBuiltin: {
        const auto* kind = value.Argument(0)->Resolve();
        return kind == nullptr || !kind->HasImmediate() || static_cast<StageInputKind>(kind->ImmediateU32()) != StageInputKind::WorkgroupId;
    }
    default:
        break;
    }
    const auto address = AddressOpcodeInfoOf(value.Opcode()).access;
    if (address == AddressAccess::Read) {
        const auto index = value.Flags<MemoryFlags>().index;
        const auto& memory = program.Resources().memoryInfo;
        if (index < memory.size() && memory[index].kind == ResourceKind::ScalarAddress) return false;
    }
    return address != AddressAccess::None || BufferAccessOf(value.Opcode()) != BufferAccess::None || SharedAccessOf(value.Opcode()) != SharedAccess::None || ImageOpcodeInfoOf(value.Opcode()).access != ImageAccess::None;
}

}

namespace {

class AddressBound {
public:
    std::optional<std::uint64_t> Of(const IrValue* value) {
        if (value == nullptr) return std::nullopt;
        value = value->Resolve();
        if (value == nullptr) return std::nullopt;
        if (value->HasImmediate()) return static_cast<std::uint64_t>(value->ImmediateU32());
        if (const auto known = bounds.find(value); known != bounds.end()) return known->second;
        if (!visiting.insert(value).second || visiting.size() > MaxDepth) return std::nullopt;
        const auto result = compute(*value);
        visiting.erase(value);
        bounds.emplace(value, result);
        return result;
    }

    std::optional<std::uint64_t> OfWhere(const IrValue* value, const IrValue* condition) {
        if (condition != nullptr) condition = condition->Resolve();
        if (condition != assumed) {
            bounds.clear();
            assumed = condition;
        }
        return Of(value);
    }

private:
    static constexpr std::size_t MaxDepth = 256;
    static constexpr std::uint64_t Max32 = 0xffffffffull;

    static std::optional<std::uint64_t> fits(std::uint64_t value) {
        return value <= Max32 ? std::optional<std::uint64_t>(value) : std::nullopt;
    }
    static std::uint64_t ones(std::uint64_t value) {
        std::uint64_t mask = 0;
        while (mask < value) mask = (mask << 1u) | 1u;
        return mask;
    }

    std::optional<std::uint64_t> compute(const IrValue& value) {
        const auto argument = [&](std::size_t index) { return index < value.ArgumentCount() ? Of(value.Argument(index)) : std::nullopt; };
        switch (value.Opcode()) {
        case IrOpcode::LaneId:
            return 63u;
        case IrOpcode::BitCount32:
            return 32u;
        case IrOpcode::IAdd32: {
            const auto a = argument(0), b = argument(1);
            if (!a || !b) return std::nullopt;
            return fits(*a + *b);
        }
        case IrOpcode::IMul32: {
            const auto a = argument(0), b = argument(1);
            if (!a || !b || (*b != 0 && *a > Max32 / *b)) return std::nullopt;
            return *a * *b;
        }
        case IrOpcode::ShiftLeftLogical32:
        case IrOpcode::IShiftLeft32: {
            const auto a = argument(0), b = argument(1);
            if (!a || !b || *b >= 32u) return std::nullopt;
            return fits(*a << *b);
        }
        case IrOpcode::ShiftRightLogical32:
        case IrOpcode::IShiftRightLogical32:
            return argument(0);
        case IrOpcode::BitwiseAnd32:
        case IrOpcode::IAnd32: {
            const auto a = argument(0), b = argument(1);
            if (a && b) return std::min(*a, *b);
            return a ? a : b;
        }
        case IrOpcode::BitwiseOr32:
        case IrOpcode::IOr32:
        case IrOpcode::BitwiseXor32:
        case IrOpcode::IXor32: {
            const auto a = argument(0), b = argument(1);
            if (!a || !b) return std::nullopt;
            return ones(std::max(*a, *b));
        }
        case IrOpcode::UMin32: {
            const auto a = argument(0), b = argument(1);
            if (a && b) return std::min(*a, *b);
            return a ? a : b;
        }
        case IrOpcode::UMax32: {
            const auto a = argument(0), b = argument(1);
            if (!a || !b) return std::nullopt;
            return std::max(*a, *b);
        }
        case IrOpcode::SelectU32:
            return merged(value);
        case IrOpcode::BitFieldUExtract: {
            const auto width = argument(2);
            if (width && *width < 32u) return (1ull << *width) - 1u;
            return argument(0);
        }
        case IrOpcode::Phi:
            return merged(value);
        default:
            return std::nullopt;
        }
    }

    static bool same(const IrValue* a, const IrValue* b, std::uint32_t depth = 0) {
        if (a != nullptr) a = a->Resolve();
        if (b != nullptr) b = b->Resolve();
        if (a == nullptr || b == nullptr) return false;
        if (depth == 0u && (a->HasImmediate() || b->HasImmediate())) return false;
        if (a == b) return true;
        if (a->HasImmediate() || b->HasImmediate()) return a->HasImmediate() && b->HasImmediate() && a->Type() == b->Type() && a->ImmediateU32() == b->ImmediateU32();
        if (depth > 8u || a->Opcode() != b->Opcode() || a->ArgumentCount() != b->ArgumentCount()) return false;
        switch (a->Opcode()) {
        case IrOpcode::LogicalAnd:
        case IrOpcode::LogicalOr:
        case IrOpcode::LogicalNot:
        case IrOpcode::IEqual32:
        case IrOpcode::INotEqual32:
        case IrOpcode::BitwiseAnd32:
        case IrOpcode::ShiftRightLogical32:
            break;
        default:
            return false;
        }
        for (std::size_t index = 0; index < a->ArgumentCount(); ++index) {
            if (!same(a->Argument(index), b->Argument(index), depth + 1u)) return false;
        }
        return true;
    }

    std::optional<std::uint64_t> merged(const IrValue& root) {
        std::vector<const IrValue*> members{&root};
        std::vector<const IrValue*> leaves;
        bool bounded = true;
        for (std::size_t next = 0; next < members.size() && bounded; ++next) {
            const auto& member = *members[next];
            const bool select = member.Opcode() == IrOpcode::SelectU32;
            const std::size_t end = select && assumed != nullptr && member.ArgumentCount() == 3u && same(member.Argument(0), assumed) ? 2u : member.ArgumentCount();
            for (std::size_t index = select ? 1u : 0u; index < end; ++index) {
                const IrValue* incoming = member.Argument(index);
                if (incoming != nullptr) incoming = incoming->Resolve();
                if (incoming == nullptr) {
                    bounded = false;
                    break;
                }
                if (incoming->HasImmediate() || (incoming->Opcode() != IrOpcode::Phi && incoming->Opcode() != IrOpcode::SelectU32)) {
                    leaves.push_back(incoming);
                    continue;
                }
                if (std::find(members.begin(), members.end(), incoming) != members.end()) continue;
                if (!visiting.insert(incoming).second || members.size() >= MaxDepth) {
                    bounded = false;
                    break;
                }
                members.push_back(incoming);
            }
        }
        std::uint64_t result = 0;
        for (std::size_t index = 0; index < leaves.size() && bounded; ++index) {
            const auto leaf = Of(leaves[index]);
            if (!leaf) bounded = false;
            else result = std::max(result, *leaf);
        }
        for (std::size_t index = 1; index < members.size(); ++index) visiting.erase(members[index]);
        return bounded ? std::optional<std::uint64_t>(result) : std::nullopt;
    }

    std::unordered_map<const IrValue*, std::optional<std::uint64_t>> bounds;
    std::unordered_set<const IrValue*> visiting;
    const IrValue* assumed = nullptr;
};

std::uint32_t SharedAccessDwords(IrOpcode opcode) {
    switch (opcode) {
    case IrOpcode::LoadSharedU8:
    case IrOpcode::LoadSharedU16:
    case IrOpcode::LoadSharedU32:
    case IrOpcode::WriteSharedU8:
    case IrOpcode::WriteSharedU16:
    case IrOpcode::WriteSharedU32:
    case IrOpcode::SharedAtomicFMin32:
    case IrOpcode::SharedAtomicFMax32:
    case IrOpcode::SharedAtomicSwap32:
    case IrOpcode::SharedAtomicIAdd32:
    case IrOpcode::SharedAtomicISub32:
    case IrOpcode::SharedAtomicInc32:
    case IrOpcode::SharedAtomicDec32:
    case IrOpcode::SharedAtomicSMin32:
    case IrOpcode::SharedAtomicUMin32:
    case IrOpcode::SharedAtomicSMax32:
    case IrOpcode::SharedAtomicUMax32:
    case IrOpcode::SharedAtomicAnd32:
    case IrOpcode::SharedAtomicOr32:
    case IrOpcode::SharedAtomicXor32:
    case IrOpcode::SharedAtomicRsub32:
    case IrOpcode::SharedAtomicFAdd32:
    case IrOpcode::SharedAtomicCmpst32:
    case IrOpcode::SharedAtomicCmpstF32:
    case IrOpcode::SharedAtomicMskor32:
    case IrOpcode::SharedAtomicWrap32:
        return 1u;
    case IrOpcode::LoadSharedU32x2:
    case IrOpcode::WriteSharedU32x2:
        return 2u;
    case IrOpcode::LoadSharedU32x3:
    case IrOpcode::WriteSharedU32x3:
        return 3u;
    case IrOpcode::LoadSharedU32x4:
    case IrOpcode::WriteSharedU32x4:
        return 4u;
    default:
        return 0u;
    }
}

}

namespace {

struct LaneAffine {
    std::uint64_t stride = 0;
    std::uint64_t constant = 0;
};

std::optional<std::uint64_t> LaneAffineMaximum(const LaneAffine& affine);

std::optional<LaneAffine> LaneAffineOf(const IrValue* value, std::uint32_t depth, std::unordered_map<const IrValue*, LaneAffine>& cache) {
    if (value == nullptr || depth > 64u) return std::nullopt;
    value = value->Resolve();
    if (value == nullptr) return std::nullopt;
    if (const auto found = cache.find(value); found != cache.end()) return found->second;
    if (value->HasImmediate()) return LaneAffine{0u, value->ImmediateU32()};
    const auto argument = [&](std::size_t index) { return index < value->ArgumentCount() ? LaneAffineOf(value->Argument(index), depth + 1u, cache) : std::nullopt; };
    std::optional<LaneAffine> result;
    switch (value->Opcode()) {
    case IrOpcode::LaneId:
        result = LaneAffine{1u, 0u};
        break;
    case IrOpcode::IAdd32: {
        const auto a = argument(0), b = argument(1);
        if (a && b) result = LaneAffine{a->stride + b->stride, a->constant + b->constant};
        break;
    }
    case IrOpcode::ISub32: {
        const auto a = argument(0), b = argument(1);
        if (a && b && b->stride == 0u && a->constant >= b->constant) result = LaneAffine{a->stride, a->constant - b->constant};
        break;
    }
    case IrOpcode::IMul32: {
        const auto a = argument(0), b = argument(1);
        if (!a || !b) break;
        if (a->stride == 0u) result = LaneAffine{b->stride * a->constant, b->constant * a->constant};
        else if (b->stride == 0u) result = LaneAffine{a->stride * b->constant, a->constant * b->constant};
        break;
    }
    case IrOpcode::ShiftLeftLogical32:
    case IrOpcode::IShiftLeft32: {
        const auto a = argument(0), b = argument(1);
        if (a && b && b->stride == 0u && b->constant < 32u) result = LaneAffine{a->stride << b->constant, a->constant << b->constant};
        break;
    }
    default:
        break;
    }
    if (result && !LaneAffineMaximum(*result)) result.reset();
    if (result) cache.emplace(value, *result);
    return result;
}

std::optional<std::uint64_t> LaneAffineMaximum(const LaneAffine& affine) {
    constexpr std::uint64_t maxAddress = 0xffffffffull;
    constexpr std::uint64_t maxLane = 63u;
    if (affine.constant > maxAddress || affine.stride > (maxAddress - affine.constant) / maxLane) return std::nullopt;
    return affine.constant + affine.stride * maxLane;
}

}

std::uint32_t FunctionLdsDwords(const IrProgram& program) {
    AddressBound bound;
    std::unordered_map<const IrValue*, LaneAffine> affineCache;
    std::uint64_t needed = 0;
    for (const IrBlock* block : program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            const auto access = SharedAccessOf(inst->Opcode());
            if (access == SharedAccess::None) continue;
            const auto index = inst->Flags<MemoryFlags>().index;
            if (index >= program.Resources().memoryInfo.size()) return FunctionLdsDwordLimit;
            const auto& memory = program.Resources().memoryInfo[index];
            if (memory.kind != ResourceKind::Lds) continue;
            if (access == SharedAccess::Append || access == SharedAccess::Consume) {
                needed = std::max<std::uint64_t>(needed, (std::uint64_t{memory.offset} >> 2u) + 1u);
                if (needed >= FunctionLdsDwordLimit) return FunctionLdsDwordLimit;
                continue;
            }
            const auto dwords = SharedAccessDwords(inst->Opcode());
            if (dwords == 0u || inst->ArgumentCount() == 0) return FunctionLdsDwordLimit;
            auto address = bound.OfWhere(inst->Argument(0), inst->Argument(inst->ArgumentCount() - 1u));
            if (!address) {
                const auto affine = LaneAffineOf(inst->Argument(0), 0u, affineCache);
                if (!affine || !(address = LaneAffineMaximum(*affine))) return FunctionLdsDwordLimit;
            }
            if (!address || *address + memory.offset > 0xffffffffull) return FunctionLdsDwordLimit;
            needed = std::max(needed, ((*address + memory.offset) >> 2u) + dwords);
            if (needed >= FunctionLdsDwordLimit) return FunctionLdsDwordLimit;
        }
    }
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(std::max<std::uint64_t>((needed + 63u) & ~63ull, 64u), FunctionLdsDwordLimit));
}

std::unordered_map<const IrValue*, std::uint32_t> FunctionLdsLaneAddresses(const IrProgram& program, std::uint32_t dwords) {
    std::unordered_map<const IrValue*, std::uint32_t> addresses;
    if (dwords >= FunctionLdsDwordLimit) return {};
    std::optional<std::uint64_t> stride;
    std::unordered_map<const IrValue*, LaneAffine> affineCache;
    for (const IrBlock* block : program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            if (SharedAccessOf(inst->Opcode()) == SharedAccess::None) continue;
            const auto& memory = program.Resources().memoryInfo[inst->Flags<MemoryFlags>().index];
            if (memory.kind != ResourceKind::Lds) continue;
            const auto affine = LaneAffineOf(inst->Argument(0), 0u, affineCache);
            if (!affine || affine->stride % 4u != 0u || (stride && *stride != affine->stride)) return {};
            stride = affine->stride;
            if (affine->constant + memory.offset > 0xffffffffull) return {};
            addresses.emplace(inst, static_cast<std::uint32_t>(affine->constant));
        }
    }
    if (!stride || *stride == 0u) return {};
    return addresses;
}

bool IsSplittableBufferAtomic64(const IrValue* inst) {
    switch (inst->Opcode()) {
    case IrOpcode::BufferAtomicOr64:
    case IrOpcode::BufferAtomicAnd64:
    case IrOpcode::BufferAtomicXor64:
        return !inst->HasUses();
    default:
        return false;
    }
}

SpirvRequirements AnalyzeProgramRequirements(const IrProgram& program) {
    bool storageWrites = false;
    bool memoryAtomics = false;
    SpirvRequirements requirements {};
    std::optional<IrOpcode> splitOpcode;
    for (const IrBlock* block : program.BlockOrder()) {
        for (const IrValue* inst : block->Instructions()) {
            const auto addressAccess = AddressOpcodeInfoOf(inst->Opcode()).access;
            if ((BufferAccessOf(inst->Opcode()) == BufferAccess::Atomic || addressAccess == AddressAccess::Atomic) && inst->Type() == IrType::U64) {
                requirements.bufferInt64Atomics = true;
                requirements.addressInt64Atomics = requirements.addressInt64Atomics || addressAccess == AddressAccess::Atomic;
                if (!IsSplittableBufferAtomic64(inst)) {
                    requirements.bufferInt64AtomicsExact = true;
                } else if (!splitOpcode) {
                    splitOpcode = inst->Opcode();
                } else if (*splitOpcode != inst->Opcode()) {
                    requirements.bufferInt64AtomicsExact = true;
                }
            }
            if (IsImageAtomic64Opcode(inst->Opcode())) {
                requirements.imageInt64Atomics = true;
            }
            if (inst->Opcode() == IrOpcode::FPInterpolateF32 || inst->Opcode() == IrOpcode::FPInterpolateF16) {
                requirements.float64Interpolation = true;
            } else if (IsFloat64Opcode(inst->Opcode())) {
                requirements.float64 = true;
                requirements.float64NeedsDevice = requirements.float64NeedsDevice || !IsIntegerFloat64Opcode(inst->Opcode());
                requirements.float64Rounded = requirements.float64Rounded || inst->Opcode() == IrOpcode::FPAddRound64 || inst->Opcode() == IrOpcode::FPMulRound64 || inst->Opcode() == IrOpcode::FPFmaRound64 || inst->Opcode() == IrOpcode::FPFmaScaleRound64;
            }
            if (addressAccess != AddressAccess::None) {
                const auto memoryIndex = inst->Flags<MemoryFlags>().index;
                if (memoryIndex >= program.Resources().memoryInfo.size()) {
                    throw std::runtime_error("address operation has invalid memory metadata");
                }
                const auto& memory = program.Resources().memoryInfo.at(memoryIndex);
                if (!memory.planningOnly) {
                    memoryAtomics = memoryAtomics || addressAccess == AddressAccess::Atomic;
                    requirements.coherentAddresses = requirements.coherentAddresses || memory.coherent;
                }
                if (memory.kind == ResourceKind::Scratch) {
                    if (program.Info().scratchDwords == 0u) {
                        throw std::runtime_error("scratch operation has no per-thread storage");
                    }
                    requirements.functionScratch = true;
                }
                if (memory.kind == ResourceKind::Flat && program.Resources().stage == IrShaderStage::Compute && program.Info().scratchDwords != 0u) {
                    requirements.functionScratch = true;
                }
                if (memory.kind == ResourceKind::Flat && program.Resources().stage == IrShaderStage::Compute && addressAccess == AddressAccess::Atomic && inst->Type() == IrType::U64) {
                    requirements.ldsLock = true;
                    requirements.subgroupBallot = true;
                }
            }
            if (BufferAccessOf(inst->Opcode()) != BufferAccess::None) {
                const auto memoryIndex = inst->Flags<MemoryFlags>().index;
                if (memoryIndex >= program.Resources().memoryInfo.size()) {
                    throw std::runtime_error("buffer operation has invalid memory metadata");
                }
                const auto& memory = program.Resources().memoryInfo.at(memoryIndex);
                if (!memory.planningOnly) {
                    memoryAtomics = memoryAtomics || BufferAccessOf(inst->Opcode()) == BufferAccess::Atomic;
                    requirements.coherentBuffers = requirements.coherentBuffers || (memory.coherent && !memory.gpuDescriptor);
                    requirements.coherentAddresses = requirements.coherentAddresses || (memory.coherent && memory.gpuDescriptor);
                    const bool pair = inst->Opcode() == IrOpcode::LoadBufferU32x2 || inst->Opcode() == IrOpcode::StoreBufferU32x2;
                    requirements.coherentBufferPairs = requirements.coherentBufferPairs || (pair && memory.coherent && !memory.gpuDescriptor);
                    requirements.subgroupLocalInvocationId = requirements.subgroupLocalInvocationId || program.Resources().stage == IrShaderStage::Compute;
                }
            }
            const auto bufferAccess = BufferAccessOf(inst->Opcode());
            const auto imageAccess = ImageOpcodeInfoOf(inst->Opcode()).access;
            const auto sharedAccess = SharedAccessOf(inst->Opcode());
            storageWrites = storageWrites ||
                (bufferAccess != BufferAccess::None && bufferAccess != BufferAccess::Read) ||
                (addressAccess != AddressAccess::None && addressAccess != AddressAccess::Read) ||
                (imageAccess != ImageAccess::None && imageAccess != ImageAccess::Read) || sharedAccess != SharedAccess::None;
            if (sharedAccess == SharedAccess::Atomic && inst->Type() == IrType::U64) {
                requirements.sharedInt64Atomics = true;
            }
            if (sharedAccess != SharedAccess::None) {
                const auto index = inst->Flags<MemoryFlags>().index;
                if (index >= program.Resources().memoryInfo.size()) {
                    throw std::runtime_error("shared operation has invalid memory metadata");
                }
                const auto& memory = program.Resources().memoryInfo.at(index);
                const auto kind = memory.kind;
                if (program.Resources().stage == IrShaderStage::Compute && inst->Opcode() == IrOpcode::SharedAtomicMskor32 && memory.orderedConditionalExchange) {
                    requirements.orderedLdsLanes = true;
                }
                if (program.Resources().stage == IrShaderStage::Compute && (inst->Opcode() == IrOpcode::SharedAtomicSwap32 || inst->Opcode() == IrOpcode::SharedAtomicSwap64) && memory.orderedWriteExchange) {
                    requirements.orderedWriteExchange = true;
                }
                if (kind != ResourceKind::Lds && kind != ResourceKind::Gds) {
                    throw std::runtime_error("shared operation has invalid resource kind");
                }
                if (sharedAccess == SharedAccess::Atomic && inst->Type() == IrType::U64 && kind == ResourceKind::Gds) {
                    requirements.gdsInt64Atomics = true;
                }
                if (kind == ResourceKind::Gds && (sharedAccess == SharedAccess::Atomic || sharedAccess == SharedAccess::Append || sharedAccess == SharedAccess::Consume)) {
                    requirements.gdsAtomics = true;
                }
                if (program.Resources().stage != IrShaderStage::Compute && program.Resources().stage != IrShaderStage::Mesh && kind == ResourceKind::Lds) {
                    requirements.functionLds = true;
                } else if (sharedAccess == SharedAccess::Atomic && inst->Type() == IrType::U64 && kind == ResourceKind::Lds) {
                    requirements.ldsLock = true;
                    requirements.subgroupBallot = true;
                }
                if ((inst->Opcode() == IrOpcode::DataOrderedCount || inst->Opcode() == IrOpcode::DataOrderedSwap) && kind == ResourceKind::Gds && program.Resources().stage == IrShaderStage::Compute) {
                    requirements.orderedAppend = true;
                }
                if (sharedAccess == SharedAccess::Append || sharedAccess == SharedAccess::Consume) {
                    requirements.subgroupBallot = true;
                    requirements.subgroupShuffle = true;
                    requirements.subgroupLocalInvocationId = true;
                }
            }
            requirements.neighbourLaneReads = requirements.neighbourLaneReads || ReadsNeighbourLanes(program, *inst);
            requirements.offsetBarycentricReads = requirements.offsetBarycentricReads || ReadsOffsetBarycentric(*inst);
            switch (inst->Opcode()) {
            case IrOpcode::Ballot:
                requirements.subgroupBallot = true;
                break;
            case IrOpcode::DppMoveU32:
            case IrOpcode::ReadFirstLane:
            case IrOpcode::ReadLane: {
                requirements.subgroupBallot = true;
                requirements.subgroupShuffle = true;
                requirements.readFirstLane = requirements.readFirstLane || inst->Opcode() == IrOpcode::ReadFirstLane;
                if (inst->Opcode() == IrOpcode::DppMoveU32) {
                    requirements.subgroupLocalInvocationId = true;
                }
                if (inst->Opcode() == IrOpcode::ReadFirstLane) {
                    requirements.subgroupLocalInvocationId = requirements.subgroupLocalInvocationId || program.Resources().stage != IrShaderStage::TessellationControl;
                }
                break;
            }
            case IrOpcode::DppUpdateU32:
            case IrOpcode::WriteLane: {
                requirements.subgroupBallot = true;
                requirements.subgroupLocalInvocationId = true;
                break;
            }
            case IrOpcode::Permlane16U32: {
                requirements.subgroupBallot = true;
                requirements.subgroupShuffle = true;
                requirements.subgroupLocalInvocationId = true;
                break;
            }
            case IrOpcode::SwizzleU32:
            case IrOpcode::PermuteU32:
            case IrOpcode::BpermuteU32:
            case IrOpcode::HalfSwapU32: {
                requirements.subgroupBallot = true;
                requirements.subgroupShuffle = true;
                requirements.subgroupLocalInvocationId = true;
                break;
            }
            case IrOpcode::LaneId:
                requirements.subgroupLocalInvocationId = requirements.subgroupLocalInvocationId || program.Resources().stage != IrShaderStage::TessellationControl;
                break;
            case IrOpcode::ImageQueryLod:
                requirements.computeDerivatives = true;
                break;
            case IrOpcode::ImageSampleRaw:
                requirements.computeDerivatives |= program.Resources().stage == IrShaderStage::Compute && !SampleExplicitLod(program, program.Resources().memoryInfo.at(inst->Flags<MemoryFlags>().index));
                break;
            case IrOpcode::ImageGatherRaw:
                requirements.imageGatherExtended = true;
                break;
            case IrOpcode::SetAttribute: {
                const auto index = inst->Flags<ExportFlags>().index;
                if (index >= program.Metadata().exportInfo.size()) {
                    throw std::runtime_error("attribute export has invalid metadata");
                }
                if (program.Resources().stage == IrShaderStage::Pixel && program.Metadata().exportInfo.at(index).vm) {
                    requirements.pixelValidMask = true;
                }
                break;
            }
            default:
                break;
            }
        }
    }
    for (const auto& info : program.Metadata().blockInfo) {
        if (info.terminator.kind == TerminatorKind::ConditionalBranch && IsWaveMaskBranch(info.terminator.condition)) {
            requirements.subgroupBallot = true;
        }
    }
    if (requirements.functionLds) {
        requirements.functionLdsDwords = FunctionLdsDwords(program);
        requirements.functionLdsAddresses = FunctionLdsLaneAddresses(program, requirements.functionLdsDwords);
        if (!requirements.functionLdsAddresses.empty()) {
            std::uint64_t needed = 0;
            for (const auto& [inst, address] : requirements.functionLdsAddresses) {
                const auto offset = program.Resources().memoryInfo[inst->Flags<MemoryFlags>().index].offset;
                needed = std::max<std::uint64_t>(needed, ((std::uint64_t{address} + offset) >> 2u) + SharedAccessDwords(inst->Opcode()));
            }
            requirements.functionLdsDwords = static_cast<std::uint32_t>(std::max<std::uint64_t>((needed + 63u) & ~63ull, 64u));
        }
    }
    const auto& info = program.Info();
    const auto writtenImage = [](const ImageResource& image) { return image.written || image.atomic || image.atomic64 || image.targetMerge; };
    requirements.readOnlyStorage = !storageWrites && program.Resources().stage == IrShaderStage::Pixel && !info.bdaWrites && !info.usesFaultBuffer && !info.usesDma &&
        std::ranges::none_of(info.buffers, [](const BufferResource& buffer) { return buffer.written || buffer.atomic; }) &&
        std::ranges::none_of(info.images, writtenImage) && std::ranges::none_of(info.runtimeImageModes, [&](const auto& modes) { return std::ranges::any_of(modes, writtenImage); });
    if (memoryAtomics && program.Metadata().invalidatesCaches) {
        requirements.coherentBuffers = true;
        requirements.coherentAddresses = true;
    }
    requirements.coherentBufferAlias = requirements.coherentBuffers && !program.Metadata().invalidatesCaches;
    return requirements;
}

bool IsWaveMaskBranch(BranchCondition condition) {
    return condition == BranchCondition::ExecZero || condition == BranchCondition::ExecNonZero || condition == BranchCondition::VccZero || condition == BranchCondition::VccNonZero;
}

std::unordered_set<const IrValue*> WaveUniformValues(const IrProgram& program) {
    std::unordered_map<const IrValue*, bool> varying;
    const auto isVarying = [&](const IrValue* value) {
        const auto* resolved = value->Resolve();
        if (resolved == nullptr || resolved->HasImmediate()) return false;
        const auto found = varying.find(resolved);
        return found != varying.end() && found->second;
    };
    bool changed = true;
    while (changed) {
        changed = false;
        for (const IrBlock* block : program.BlockOrder()) {
            for (const IrValue* inst : block->Instructions()) {
                auto& entry = varying[inst];
                if (entry) continue;
                bool lanes = !UniformSource(*inst) && LaneSource(program, *inst);
                for (std::size_t index = 0; !lanes && !UniformSource(*inst) && index < inst->ArgumentCount(); index++) {
                    if (inst->Argument(index) != nullptr) lanes = isVarying(inst->Argument(index));
                }
                if (lanes) {
                    entry = true;
                    changed = true;
                }
            }
        }
    }
    std::unordered_set<const IrValue*> uniform;
    for (const auto& [value, lanes] : varying) {
        if (!lanes) uniform.insert(value);
    }
    return uniform;
}

bool IsIntegerFloat64Opcode(IrOpcode opcode) {
    return opcode == IrOpcode::FPAdd64 || opcode == IrOpcode::FPMul64 || opcode == IrOpcode::FPAddRound64 || opcode == IrOpcode::FPMulRound64 || opcode == IrOpcode::FPFmaRound64 || opcode == IrOpcode::FPFmaScaleRound64 || opcode == IrOpcode::ConvertF32F64 || opcode == IrOpcode::ConvertF64F32;
}

}
