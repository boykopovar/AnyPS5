#include "SpirvBackend/SpirvRuntimeBuffer.hpp"
#include "SpirvBackend/SpirvEmitterInstructions.hpp"
#include "SpirvBackend/SpirvBda.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include "SpirvBackend/SpirvMemory/SpirvInputOutput.hpp"
#include "PipelineSpecialization.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <span>
#include <unordered_map>
#include <utility>
#include <string>
#include <vector>

namespace ShaderRecompiler {
namespace {

struct RuntimeDescriptor {
    std::uint32_t base;
    std::uint32_t records;
    std::uint32_t stride;
    std::uint32_t word3;
    std::uint32_t swizzle;
    std::uint32_t index;
    std::uint32_t valid;
    std::uint32_t offset = 0;
    std::uint32_t soffset = 0;
    std::uint32_t hasRecords = 0;
    const RuntimeBufferFields* fields = nullptr;
};

struct RuntimeAddress {
    std::uint32_t guest;
    std::uint32_t inBounds;
    std::uint32_t relative = 0u;
};

struct ScalarWordRange {
    std::uint32_t end;
    std::uint32_t wholeBinding;
};

std::uint32_t field(SpirvEmitterState& state, std::uint32_t word, std::uint32_t offset, std::uint32_t count) {
    return EmitBitFieldUExtract(state, word, ConstantU32(state, offset), ConstantU32(state, count));
}

std::uint32_t both(SpirvEmitterState& state, std::uint32_t left, std::uint32_t right) {
    return Binary(state, spv::OpLogicalAnd, TypeBool(state), left, right);
}

std::uint32_t equal(SpirvEmitterState& state, std::uint32_t left, std::uint32_t right) {
    return Binary(state, spv::OpIEqual, TypeBool(state), left, right);
}

std::uint32_t nonzero(SpirvEmitterState& state, std::uint32_t value) {
    return Binary(state, spv::OpINotEqual, TypeBool(state), value, ConstantU32(state, 0u));
}

std::uint32_t gcnBufferFormat(SpirvEmitterState& state, std::uint32_t index) {
    const auto u32 = TypeU32(state);
    if (state.gcnBufferFormatFunction == 0u) {
        const auto id = state.module.AllocateId();
        struct Restore {
            SpirvEmitterState& state;
            std::uint32_t label;
            ~Restore() {
                state.module.EndHelperFunction();
                state.currentLabel = label;
            }
        };
        state.module.BeginHelperFunction();
        const Restore restore{state, state.currentLabel};
        state.module.AddName(id, "gcn_buffer_format");
        state.module.AddFunction(spv::OpFunction, u32, id, spv::FunctionControlMaskNone, state.module.Type(spv::OpTypeFunction, u32, u32));
        const auto parameter = state.module.AllocateId();
        state.module.AddFunction(spv::OpFunctionParameter, u32, parameter);
        EmitLabel(state, state.module.AllocateId());
        const auto& formats = GcnBufferFormats();
        std::vector<std::uint32_t> words;
        for (std::size_t entry = 0; entry < formats.size(); entry += 4u) {
            std::uint32_t packed = 0;
            for (std::uint32_t byte = 0; byte < 4u; ++byte) packed |= static_cast<std::uint32_t>(formats[entry + byte]) << (byte * 8u);
            words.push_back(ConstantU32(state, packed));
        }
        const auto word = Binary(state, spv::OpShiftRightLogical, u32, parameter, ConstantU32(state, 2u));
        for (std::uint32_t bit = 0; words.size() > 1u; ++bit) {
            const auto odd = nonzero(state, Binary(state, spv::OpBitwiseAnd, u32, word, ConstantU32(state, 1u << bit)));
            std::vector<std::uint32_t> halves;
            for (std::size_t pair = 0; pair < words.size(); pair += 2u) halves.push_back(words[pair] == words[pair + 1u] ? words[pair] : Select(state, u32, odd, words[pair + 1u], words[pair]));
            words = std::move(halves);
        }
        const auto shift = Binary(state, spv::OpShiftLeftLogical, u32, Binary(state, spv::OpBitwiseAnd, u32, parameter, ConstantU32(state, 3u)), ConstantU32(state, 3u));
        state.module.AddFunction(spv::OpReturnValue, EmitBitFieldUExtract(state, words.front(), shift, ConstantU32(state, 8u)));
        state.module.AddFunction(spv::OpFunctionEnd);
        state.gcnBufferFormatFunction = id;
    }
    const auto result = state.module.AllocateId();
    state.module.AddFunction(spv::OpFunctionCall, u32, result, state.gcnBufferFormatFunction, index);
    return result;
}

std::uint32_t gcnWord3(SpirvEmitterState& state, std::uint32_t word1, std::uint32_t word3) {
    const auto u32 = TypeU32(state);
    const auto format = gcnBufferFormat(state, field(state, word3, 12u, 7u));
    const auto outOfBounds = Select(state, u32, nonzero(state, field(state, word1, 16u, 14u)), ConstantU32(state, 1u << 28u), ConstantU32(state, 3u << 28u));
    const auto kept = Binary(state, spv::OpBitwiseAnd, u32, word3, ConstantU32(state, 0xc0f80fffu));
    return Binary(state, spv::OpBitwiseOr, u32, Binary(state, spv::OpBitwiseOr, u32, kept, Binary(state, spv::OpShiftLeftLogical, u32, format, ConstantU32(state, 12u))), outOfBounds);
}

void faultIf(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t condition, std::uint32_t address, std::uint32_t bytes, BdaAbi::FaultReason reason) {
    auto& state = context.state;
    EmitIfCondition(state, condition, [&] { RecordBdaFault(state, address, ConstantU32(state, bytes), BdaInstructionPc(state, instruction), reason); });
    StopBdaInvocationIf(state, condition);
}

bool faultBlockDominates(const SpirvEmitterState& state, const IrBlock* dominator, const IrBlock* block) {
    while (block != nullptr) {
        if (block == dominator) return true;
        const auto found = state.faultDominators.find(block);
        if (found == state.faultDominators.end() || found->second == block) return false;
        block = found->second;
    }
    return false;
}

bool faultCheckCovered(SpirvEmitterState& state, std::vector<std::uint32_t> key, std::uint32_t guard) {
    if (!state.faultCheckDedup || state.currentBlock == nullptr || state.module.InHelperFunction()) return false;
    auto& entries = state.faultChecks[std::move(key)];
    for (const auto& entry : entries) {
        if (entry.guard != 0u && entry.guard != guard) continue;
        if (faultBlockDominates(state, entry.block, state.currentBlock)) return true;
    }
    entries.push_back({state.currentBlock, guard});
    return false;
}

std::vector<std::uint32_t> faultCheckKey(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t check) {
    const auto* handle = instruction.Argument(0)->Resolve();
    const auto& memory = context.Memory(instruction);
    const bool based = memory.gpuDescriptor || BufferAccessOf(instruction.Opcode()) == BufferAccess::Atomic;
    return {check, memory.resource, memory.gpuDescriptor ? 1u : 0u, based ? 1u : 0u, static_cast<std::uint32_t>(memory.kind), context.Arg(*handle, 0u), context.Arg(*handle, 1u), context.Arg(*handle, 2u), context.Arg(*handle, 3u)};
}

template<typename TOperation>
std::uint32_t lockedAtQword(SpirvEmitterState& state, std::uint32_t guest, std::uint32_t type, std::uint32_t zero, TOperation&& operation) {
    return LockedDeviceUpdate(state, EmitQwordAtomicLockPointer(state, guest), type, zero, std::forward<TOperation>(operation));
}

bool computeStage(const SpirvEmitterState& state) {
    return state.program.Resources().stage == IrShaderStage::Compute;
}

bool plannedBuffer(const SpirvEmitterState& state, std::uint32_t resource) {
    return resource < state.program.Info().buffers.size();
}

bool runtimeBufferStride(const SpirvEmitterState& state, std::uint32_t resource) {
    return plannedBuffer(state, resource) && PipelineSpecialization::RuntimeBufferStride(computeStage(state));
}

bool runtimeBufferFormat(const SpirvEmitterState& state, std::uint32_t resource) {
    if (!state.registrationModules && !plannedBuffer(state, resource)) return false;
    const auto& buffer = state.program.Info().buffers.at(resource);
    if (state.registrationModules && !buffer.descriptorFormatted) return true;
    return PipelineSpecialization::RuntimeBufferFormat(computeStage(state), buffer.descriptorFormatted || buffer.formattedReadMask != 0u, buffer.formatted, !buffer.written && !buffer.atomic);
}

bool absentWord3Zero(const SpirvEmitterState& state, bool gpuDescriptor) {
    return !gpuDescriptor && ((!state.registrationModules && PipelineSpecialization::RuntimeDescriptorFields(computeStage(state))) || PipelineSpecialization::RuntimeGraphicsFields(computeStage(state)));
}

bool runtimeBufferAlignment(const SpirvEmitterState& state, std::uint32_t resource) {
    if (!plannedBuffer(state, resource)) return false;
    const auto& buffer = state.program.Info().buffers[resource];
    return PipelineSpecialization::RuntimeBufferAlignment(computeStage(state), !buffer.written && !buffer.atomic);
}

std::array<std::uint32_t, 4> descriptorKey(SpirvValueEmitContext& context, const IrValue& handle) {
    return {context.Arg(handle, 0u), context.Arg(handle, 1u), context.Arg(handle, 2u), context.Arg(handle, 3u)};
}

decltype(SpirvValueEmitContext::bufferFields)& fieldCache(SpirvValueEmitContext& context) {
    return context.half != 0u && context.otherHalf != nullptr ? context.otherHalf->bufferFields : context.bufferFields;
}

const RuntimeBufferFields* cachedFields(SpirvValueEmitContext& context, const IrValue* handle) {
    const auto& state = context.state;
    if (state.module.InHelperFunction() || state.currentBlock == nullptr) return nullptr;
    auto& cache = fieldCache(context);
    const auto found = cache.find(descriptorKey(context, *handle));
    if (found == cache.end()) return nullptr;
    for (auto entry = found->second.rbegin(); entry != found->second.rend(); ++entry) {
        if (faultBlockDominates(state, entry->first, state.currentBlock)) return &entry->second;
    }
    return nullptr;
}

bool contiguousElements(const MemoryInfo& memory) {
    return memory.idxen && !GcnGuestShaders();
}

std::uint32_t boundWord3(SpirvValueEmitContext& context, const IrValue& handle, std::uint32_t word3, bool gpuDescriptor) {
    auto& state = context.state;
    if (!absentWord3Zero(state, gpuDescriptor)) return word3;
    const auto bound = both(state, nonzero(state, context.Arg(handle, 2u)), Binary(state, spv::OpLogicalOr, TypeBool(state), nonzero(state, context.Arg(handle, 0u)), nonzero(state, field(state, context.Arg(handle, 1u), 0u, 16u))));
    return Select(state, TypeU32(state), bound, word3, ConstantU32(state, 0u));
}

bool keepsType2Destination(const IrValue& instruction, const MemoryInfo& memory) {
    return instruction.ArgumentCount() > 4u && !memory.ignoresPrevious && !GcnGuestShaders();
}

RuntimeDescriptor descriptor(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t guard, bool preserveType2 = false) {
    auto& state = context.state;
    const auto* handle = instruction.Argument(0)->Resolve();
    if (handle->Opcode() != IrOpcode::GetBufferResource || handle->ArgumentCount() != 4u) context.Fail(instruction, "requires a runtime four-dword V#");
    const auto& memory = context.Memory(instruction);
    const auto* cached = cachedFields(context, handle);
    const auto known = [&](std::uint32_t RuntimeBufferFields::* member) { return cached != nullptr ? cached->*member : 0u; };
    const bool runtime = memory.gpuDescriptor || state.registrationModules || runtimeBufferStride(state, memory.resource);
    const auto first = PipelineSpecialization::BufferBase + memory.resource * PipelineSpecialization::BufferWords;
    const bool cachedWord1 = runtime && known(&RuntimeBufferFields::word1) != 0u;
    auto word1 = cachedWord1 ? known(&RuntimeBufferFields::word1) : runtime ? context.Arg(*handle, 1u) : state.module.SpecializationConstant(TypeU32(state), first, 0u);
    if (runtime && !cachedWord1 && GcnGuestShaders()) word1 = Binary(state, spv::OpBitwiseAnd, TypeU32(state), word1, ConstantU32(state, GcnBufferWord1Mask));
    const bool runtimeFormat = memory.gpuDescriptor || runtimeBufferFormat(state, memory.resource);
    const bool cachedWord3 = runtimeFormat && (runtime || !GcnGuestShaders()) && known(&RuntimeBufferFields::word3) != 0u;
    auto word3 = cachedWord3 ? known(&RuntimeBufferFields::word3) : runtimeFormat ? context.Arg(*handle, 3u) : state.module.SpecializationConstant(TypeU32(state), first + 1u, 0u);
    if (runtimeFormat && !cachedWord3 && GcnGuestShaders()) word3 = gcnWord3(state, word1, word3);
    const auto u32 = TypeU32(state);
    if (runtimeFormat) word3 = boundWord3(context, *handle, word3, memory.gpuDescriptor);
    auto base = ConstantU32(state, 0u);
    if (memory.gpuDescriptor || BufferAccessOf(instruction.Opcode()) == BufferAccess::Atomic) {
        const auto u64 = TypeScalarU64(state);
        const auto high = Binary(state, spv::OpShiftLeftLogical, u64, Unary(state, spv::OpUConvert, u64, field(state, GcnGuestShaders() ? Binary(state, spv::OpBitwiseAnd, u32, context.Arg(*handle, 1u), ConstantU32(state, GcnBufferWord1Mask)) : context.Arg(*handle, 1u), 0u, 16u)), BdaConstant(state, 32u));
        const auto low = context.Arg(*handle, 0u);
        const auto baseLow = memory.kind == ResourceKind::ScalarBuffer ? EmitAndConstant(state, low, ~3u) : low;
        base = Binary(state, spv::OpBitwiseOr, u64, Unary(state, spv::OpUConvert, u64, baseLow), high);
    }
    const auto descriptorType = field(state, word3, 30u, 2u);
    auto invalid = memory.kind == ResourceKind::ScalarBuffer ? ConstantBool(state, false) : cachedWord3 ? known(&RuntimeBufferFields::invalid) : nonzero(state, descriptorType);
    const auto discardedType2 = preserveType2 && !GcnGuestShaders() ? equal(state, descriptorType, ConstantU32(state, 2u)) : ConstantBool(state, false);
    const auto stride = cachedWord1 ? known(&RuntimeBufferFields::stride) : field(state, word1, 16u, 14u);
    auto swizzled = cachedWord1 ? known(&RuntimeBufferFields::swizzle) : both(state, nonzero(state, stride), nonzero(state, field(state, word1, 31u, 1u)));
    auto index = ConstantU32(state, 0u);
    if (context.Memory(instruction).kind == ResourceKind::Buffer) {
        index = context.Arg(instruction, 1u);
        const auto addTid = cachedWord3 ? known(&RuntimeBufferFields::addTid) : nonzero(state, field(state, word3, 23u, 1u));
        const bool gcn = GcnGuestShaders();
        if (!memory.idxen && !gcn) swizzled = both(state, swizzled, addTid);
        if (state.program.Resources().stage == IrShaderStage::Compute) {
            const auto lane = state.laneCount == 1u && state.hostSubgroupSize < state.program.WaveSize() ?
                Binary(state, spv::OpBitwiseAnd, u32, EmitLocalInvocationIndex(state), ConstantU32(state, state.program.WaveSize() - 1u)) : EmitSubgroupLocalInvocationId(state);
            if (gcn) index = Binary(state, spv::OpIAdd, u32, index, Select(state, u32, addTid, lane, ConstantU32(state, 0u)));
            else if (!memory.idxen) index = Select(state, u32, addTid, lane, index);
        } else {
            invalid = Binary(state, spv::OpLogicalOr, TypeBool(state), invalid, addTid);
        }
    }
    const bool covered = memory.gpuDescriptor && memory.kind != ResourceKind::ScalarBuffer && faultCheckCovered(state, faultCheckKey(context, instruction, 8u), guard);
    const auto faultInvalid = preserveType2 ? both(state, Unary(state, spv::OpLogicalNot, TypeBool(state), discardedType2), invalid) : invalid;
    if (memory.gpuDescriptor && !covered) faultIf(context, instruction, faultInvalid, base, 0u, BdaAbi::FaultReason::InvalidDescriptor);
    auto baseHigh = runtime ? word1 : context.Arg(*handle, 1u);
    if (!runtime && GcnGuestShaders()) baseHigh = Binary(state, spv::OpBitwiseAnd, u32, baseHigh, ConstantU32(state, GcnBufferWord1Mask));
    const auto hasRecords = known(&RuntimeBufferFields::hasRecords) != 0u ? known(&RuntimeBufferFields::hasRecords) : nonzero(state, context.Arg(*handle, 2u));
    const auto present = known(&RuntimeBufferFields::present) != 0u ? known(&RuntimeBufferFields::present) : both(state, hasRecords, Binary(state, spv::OpLogicalOr, TypeBool(state), nonzero(state, context.Arg(*handle, 0u)), nonzero(state, field(state, baseHigh, 0u, 16u))));
    const auto valid = memory.gpuDescriptor ? both(state, Unary(state, spv::OpLogicalNot, TypeBool(state), invalid), Binary(state, spv::OpINotEqual, TypeBool(state), base, BdaConstant(state, 0u))) : present;
    RuntimeDescriptor result{base, context.Arg(*handle, 2u), stride, word3, swizzled, index, valid};
    result.hasRecords = hasRecords;
    result.fields = cachedWord3 && cached->indexShift != 0u ? cached : nullptr;
    return result;
}

bool programAccess(SpirvEmitterState& state, const IrValue& access) {
    if (state.programBlocks.empty()) {
        for (const auto& block : state.program.Blocks()) state.programBlocks.insert(block.get());
    }
    return access.Parent() != nullptr && state.programBlocks.contains(access.Parent()) && access.Flags<MemoryFlags>().index < state.program.Resources().memoryInfo.size();
}

void PrepareFields(SpirvValueEmitContext& context, const IrValue& handle) {
    auto& state = context.state;
    if (!PipelineSpecialization::RuntimeBufferWords(computeStage(state)) || state.module.InHelperFunction() || state.nestedRegionDepth != 0u || state.currentBlock == nullptr || handle.ArgumentCount() != 4u) return;
    bool direct = false;
    bool word1 = false;
    bool word3 = false;
    bool bounds = false;
    bool misalignment = false;
    for (const auto* user : handle.Uses()) {
        if (user == nullptr || user->ArgumentCount() == 0u || user->Argument(0)->Resolve() != &handle || BufferAccessOf(user->Opcode()) == BufferAccess::None) continue;
        if (!programAccess(state, *user)) continue;
        const auto& memory = context.Memory(*user);
        if (memory.kind != ResourceKind::Buffer && memory.kind != ResourceKind::ScalarBuffer) continue;
        const bool runtimeWord3 = memory.gpuDescriptor || runtimeBufferFormat(state, memory.resource);
        direct |= !memory.gpuDescriptor;
        word1 |= memory.gpuDescriptor || state.registrationModules || runtimeBufferStride(state, memory.resource);
        word3 |= runtimeWord3;
        bounds |= runtimeWord3 && memory.kind == ResourceKind::Buffer;
        misalignment |= !memory.gpuDescriptor && runtimeBufferAlignment(state, memory.resource);
    }
    if (!direct && !word1 && !word3) return;
    const auto* existing = cachedFields(context, &handle);
    auto fields = existing != nullptr ? *existing : RuntimeBufferFields{};
    bool added = false;
    const auto u32 = TypeU32(state);
    auto high = fields.word1;
    const auto masked = [&] {
        if (high == 0u) {
            high = context.Arg(handle, 1u);
            if (GcnGuestShaders()) high = Binary(state, spv::OpBitwiseAnd, u32, high, ConstantU32(state, GcnBufferWord1Mask));
        }
        return high;
    };
    if (word1 && fields.word1 == 0u) {
        fields.word1 = masked();
        fields.stride = field(state, fields.word1, 16u, 14u);
        fields.swizzle = both(state, nonzero(state, fields.stride), nonzero(state, field(state, fields.word1, 31u, 1u)));
        added = true;
    }
    if (direct && fields.present == 0u) {
        fields.hasRecords = nonzero(state, context.Arg(handle, 2u));
        fields.present = both(state, fields.hasRecords, Binary(state, spv::OpLogicalOr, TypeBool(state), nonzero(state, context.Arg(handle, 0u)), nonzero(state, field(state, masked(), 0u, 16u))));
        added = true;
    }
    if (misalignment && fields.misalignment == 0u) {
        fields.misalignment = Select(state, u32, fields.present, EmitAndConstant(state, context.Arg(handle, 0u), 3u), ConstantU32(state, 0u));
        added = true;
    }
    if (word3 && (word1 || !GcnGuestShaders()) && fields.word3 == 0u) {
        fields.word3 = GcnGuestShaders() ? gcnWord3(state, masked(), context.Arg(handle, 3u)) : context.Arg(handle, 3u);
        fields.invalid = nonzero(state, field(state, fields.word3, 30u, 2u));
        fields.addTid = nonzero(state, field(state, fields.word3, 23u, 1u));
        added = true;
    }
    if (bounds && fields.word3 != 0u && fields.indexShift == 0u) {
        fields.indexShift = Binary(state, spv::OpIAdd, u32, field(state, fields.word3, 21u, 2u), ConstantU32(state, 3u));
        fields.indices = Binary(state, spv::OpShiftLeftLogical, u32, ConstantU32(state, 1u), fields.indexShift);
        fields.indexMask = Binary(state, spv::OpISub, u32, fields.indices, ConstantU32(state, 1u));
        const auto mode = field(state, fields.word3, 28u, 2u);
        fields.modeZero = equal(state, mode, ConstantU32(state, 0u));
        fields.modeTwo = equal(state, mode, ConstantU32(state, 2u));
        fields.modeRaw = equal(state, mode, ConstantU32(state, 3u));
        fields.formatPresent = nonzero(state, field(state, fields.word3, 12u, 7u));
        added = true;
    }
    if (added) fieldCache(context)[descriptorKey(context, handle)].emplace_back(state.currentBlock, fields);
}

bool AlignsRawDwordAddress(SpirvValueEmitContext& context, const IrValue& instruction) {
    const auto& memory = context.Memory(instruction);
    const auto opcode = instruction.Opcode();
    const auto scalar = opcode == IrOpcode::LoadBufferU32 || opcode == IrOpcode::StoreBufferU32;
    return scalar && memory.kind == ResourceKind::Buffer && !memory.formatted && memory.dataBits == 32u && BufferAccessOf(opcode) != BufferAccess::Atomic;
}

struct RuntimeAddressContext {
    std::uint32_t soffset = 0;
    bool noSoffset = false;
    bool zeroIndex = false;
    std::uint32_t indices = 0;
    std::uint32_t indexMsbStride = 0;
    std::uint32_t indexLsbShifted = 0;
    std::uint32_t elementMask = 0;
    std::uint32_t indexStride = 0;
    std::uint32_t modeZero = 0;
    std::uint32_t modeTwo = 0;
    std::uint32_t modeRaw = 0;
    std::uint32_t rawRecords = 0;
    std::uint32_t described = 0;
    std::uint32_t offsetSize = 0;
    std::uint32_t indexAllowed = 0;
    std::uint32_t gpuBase = 0;
    bool alignDword = false;
};

struct OffsetBound {
    std::uint32_t usable;
    std::uint32_t last;
};

RuntimeAddressContext prepareAddressContext(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto add = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpIAdd, u32, left, right); };
    const auto mul = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpIMul, u32, left, right); };
    const auto* fields = resource.fields;
    RuntimeAddressContext prepared{};
    prepared.alignDword = AlignsRawDwordAddress(context, instruction);
    prepared.soffset = resource.soffset != 0u ? resource.soffset : context.Arg(instruction, 3u);
    prepared.noSoffset = prepared.soffset == constant(0u);
    prepared.zeroIndex = resource.index == constant(0u);
    const auto indexShift = fields != nullptr ? fields->indexShift : add(field(state, resource.word3, 21u, 2u), constant(3u));
    prepared.indices = fields != nullptr ? fields->indices : Binary(state, spv::OpShiftLeftLogical, u32, constant(1u), indexShift);
    const auto elementShift = GcnGuestShaders() ? add(field(state, resource.word3, 19u, 2u), constant(1u)) : constant(2u);
    prepared.elementMask = GcnGuestShaders() ? Binary(state, spv::OpISub, u32, Binary(state, spv::OpShiftLeftLogical, u32, constant(1u), elementShift), constant(1u)) : constant(3u);
    if (!prepared.zeroIndex) {
        const auto indexMsb = Binary(state, spv::OpShiftRightLogical, u32, resource.index, indexShift);
        const auto indexLsb = Binary(state, spv::OpBitwiseAnd, u32, resource.index, fields != nullptr ? fields->indexMask : Binary(state, spv::OpISub, u32, prepared.indices, constant(1u)));
        prepared.indexMsbStride = mul(indexMsb, resource.stride);
        prepared.indexLsbShifted = Binary(state, spv::OpShiftLeftLogical, u32, indexLsb, elementShift);
        const auto indexedSb = equal(state, field(state, resource.word3, 30u, 2u), constant(3u));
        prepared.indexStride = Select(state, u32, indexedSb, resource.index, mul(resource.index, resource.stride));
    }
    const auto mode = fields != nullptr ? 0u : field(state, resource.word3, 28u, 2u);
    prepared.modeTwo = fields != nullptr ? fields->modeTwo : equal(state, mode, constant(2u));
    prepared.modeZero = fields != nullptr ? fields->modeZero : equal(state, mode, constant(0u));
    prepared.modeRaw = fields != nullptr ? fields->modeRaw : equal(state, mode, constant(3u));
    prepared.rawRecords = prepared.noSoffset ? resource.records : Binary(state, spv::OpISub, u32, resource.records, prepared.soffset);
    const auto formatPresent = fields != nullptr ? fields->formatPresent : nonzero(state, field(state, resource.word3, 12u, 7u));
    prepared.described = both(state, resource.valid, formatPresent);
    if (context.Memory(instruction).gpuDescriptor) {
        prepared.gpuBase = prepared.alignDword ? Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), resource.base, BdaConstant(state, ~3ull)) : resource.base;
    }
    return prepared;
}

std::uint32_t recordsPresent(SpirvEmitterState& state, const RuntimeDescriptor& resource) {
    return resource.hasRecords != 0u ? resource.hasRecords : nonzero(state, resource.records);
}

void prepareOffsetBound(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, RuntimeAddressContext& prepared) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto rawSize = Select(state, u32, resource.swizzle, resource.stride, prepared.rawRecords);
    prepared.offsetSize = Select(state, u32, prepared.modeZero, resource.stride, Select(state, u32, prepared.modeRaw, rawSize, ConstantU32(state, ~0u)));
    prepared.indexAllowed = prepared.described;
    const bool presentWithRecords = !context.Memory(instruction).gpuDescriptor;
    const auto hasRecords = presentWithRecords ? 0u : recordsPresent(state, resource);
    if (!prepared.zeroIndex || !prepared.noSoffset) {
        const auto indexRecords = prepared.noSoffset ? resource.records : Select(state, u32, prepared.modeRaw, prepared.rawRecords, resource.records);
        const auto recordsOnly = presentWithRecords ? prepared.modeTwo : both(state, prepared.modeTwo, hasRecords);
        const auto anyIndex = Select(state, boolean, prepared.modeRaw, Unary(state, spv::OpLogicalNot, boolean, resource.swizzle), recordsOnly);
        const auto indexInBounds = Binary(state, spv::OpULessThan, boolean, resource.index, indexRecords);
        prepared.indexAllowed = both(state, prepared.indexAllowed, Binary(state, spv::OpLogicalOr, boolean, anyIndex, indexInBounds));
    } else if (!presentWithRecords) {
        prepared.indexAllowed = both(state, prepared.indexAllowed, hasRecords);
    }
    if (!prepared.noSoffset) {
        const auto soffsetInBounds = Binary(state, spv::OpULessThanEqual, boolean, prepared.soffset, resource.records);
        prepared.indexAllowed = both(state, prepared.indexAllowed, Select(state, boolean, prepared.modeRaw, soffsetInBounds, ConstantBool(state, true)));
    }
}

OffsetBound offsetBound(SpirvEmitterState& state, const RuntimeAddressContext& prepared, std::uint32_t bytes) {
    const auto u32 = TypeU32(state);
    const auto offsetChecked = Binary(state, spv::OpLogicalOr, TypeBool(state), prepared.modeZero, prepared.modeRaw);
    const auto needed = Select(state, u32, offsetChecked, bytes, ConstantU32(state, 0u));
    const auto fits = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), prepared.offsetSize, needed);
    return {both(state, prepared.indexAllowed, fits), Binary(state, spv::OpISub, u32, prepared.offsetSize, needed)};
}

std::uint32_t offsetInBounds(SpirvEmitterState& state, const OffsetBound& bound, std::uint32_t offset) {
    return both(state, bound.usable, Binary(state, spv::OpULessThanEqual, TypeBool(state), offset, bound.last));
}

std::uint32_t elementInBounds(SpirvEmitterState& state, const RuntimeDescriptor& resource, const RuntimeAddressContext& prepared, std::uint32_t offset, std::uint32_t bytes) {
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto less = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpULessThan, boolean, left, right); };
    const auto fits = [&](std::uint32_t size) {
        return both(state, Binary(state, spv::OpUGreaterThanEqual, boolean, size, bytes), Binary(state, spv::OpULessThanEqual, boolean, offset, Binary(state, spv::OpISub, u32, size, bytes)));
    };
    const auto hasRecords = recordsPresent(state, resource);
    const auto indexInBounds = prepared.zeroIndex ? hasRecords : less(resource.index, resource.records);
    const auto withinStride = fits(resource.stride);
    const auto structured = both(state, indexInBounds, withinStride);
    const auto swizzled = prepared.noSoffset ? structured : both(state, less(resource.index, prepared.rawRecords), withinStride);
    auto raw = Select(state, boolean, resource.swizzle, swizzled, fits(prepared.rawRecords));
    if (!prepared.noSoffset) raw = both(state, Binary(state, spv::OpULessThanEqual, boolean, prepared.soffset, resource.records), raw);
    const auto unchecked = Select(state, boolean, prepared.modeTwo, hasRecords, indexInBounds);
    return both(state, prepared.described, Select(state, boolean, prepared.modeZero, structured, Select(state, boolean, prepared.modeRaw, raw, unchecked)));
}

std::uint32_t byteWithContext(SpirvEmitterState& state, const RuntimeDescriptor& resource, const RuntimeAddressContext& prepared, std::uint32_t offset, std::uint32_t tail = 0u) {
    const auto u32 = TypeU32(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto add = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpIAdd, u32, left, right); };
    const auto mul = [&](std::uint32_t left, std::uint32_t right) { return Binary(state, spv::OpIMul, u32, left, right); };
    const auto offsetMsb = Binary(state, spv::OpBitwiseAnd, u32, offset, GcnGuestShaders() ? Unary(state, spv::OpNot, u32, prepared.elementMask) : constant(~3u));
    const auto offsetLsb = Binary(state, spv::OpBitwiseAnd, u32, offset, prepared.elementMask);
    const auto swizzled = prepared.zeroIndex
        ? add(mul(offsetMsb, prepared.indices), offsetLsb)
        : add(mul(add(prepared.indexMsbStride, offsetMsb), prepared.indices), add(prepared.indexLsbShifted, offsetLsb));
    const auto linear = prepared.zeroIndex ? offset : add(prepared.indexStride, offset);
    auto byte = Select(state, u32, resource.swizzle, swizzled, linear);
    if (tail != 0u) byte = add(byte, tail);
    if (!prepared.noSoffset) byte = add(byte, prepared.soffset);
    return prepared.alignDword ? Binary(state, spv::OpBitwiseAnd, u32, byte, constant(~3u)) : byte;
}

struct ScalarBufferAddress {
    std::uint32_t byte;
    std::uint32_t wideByte;
    std::uint32_t inBounds;
};

ScalarBufferAddress scalarBufferAddress(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t offset, std::uint32_t displacement, std::uint32_t bytes) {
    auto& state = context.state;
    if (std::ranges::find(state.supportedCapabilities, spv::CapabilityInt64) == state.supportedCapabilities.end()) context.Fail(instruction, "scalar buffer bounds require shaderInt64");
    state.module.EmitCapability(spv::CapabilityInt64);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto size = Select(state, u64, equal(state, resource.stride, ConstantU32(state, 0u)), Unary(state, spv::OpUConvert, u64, resource.records), Binary(state, spv::OpIMul, u64, Unary(state, spv::OpUConvert, u64, resource.stride), Unary(state, spv::OpUConvert, u64, resource.records)));
    const auto alignedOffset = EmitAndConstant(state, offset, ~3u);
    const auto byte = EmitAddU32(state, alignedOffset, ConstantU32(state, displacement & ~3u));
    const auto noCarry = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), byte, alignedOffset);
    const auto wideByte = Unary(state, spv::OpUConvert, u64, byte);
    const auto large = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), size, BdaConstant(state, std::uint64_t{1u} << 32u));
    const auto boundedSize = Select(state, u64, large, BdaConstant(state, std::uint64_t{1u} << 32u), size);
    const auto limit = Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, boundedSize, BdaConstant(state, 2u)));
    const auto word = Binary(state, spv::OpShiftRightLogical, u32, byte, ConstantU32(state, 2u));
    const auto lastWord = bytes > 4u ? EmitAddU32(state, word, ConstantU32(state, bytes / 4u - 1u)) : word;
    const auto inBounds = both(state, noCarry, both(state, resource.valid, Binary(state, spv::OpULessThan, TypeBool(state), lastWord, limit)));
    return {byte, wideByte, inBounds};
}

RuntimeAddress scalarComponentAddress(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t componentOffset, std::uint32_t bytes) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto scalar = scalarBufferAddress(context, instruction, resource, context.Arg(instruction, 2u), memory.offset + componentOffset, bytes);
    return {memory.gpuDescriptor ? Binary(state, spv::OpIAdd, TypeScalarU64(state), resource.base, scalar.wideByte) : scalar.byte, scalar.inBounds};
}

RuntimeAddress byteAddress(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t offset, std::uint32_t bytes, std::uint32_t tail) {
    auto& state = context.state;
    const auto prepared = prepareAddressContext(context, instruction, resource);
    const auto checked = tail != 0u ? Binary(state, spv::OpIAdd, TypeU32(state), offset, tail) : offset;
    const auto byte = byteWithContext(state, resource, prepared, offset, tail);
    return {byte, elementInBounds(state, resource, prepared, checked, bytes), byte};
}

std::uint32_t componentByteOffset(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t componentOffset) {
    auto& state = context.state;
    const auto baseOffset = resource.offset != 0u ? resource.offset : context.Arg(instruction, 2u);
    const auto addend = resource.offset != 0u ? componentOffset : context.Memory(instruction).offset + componentOffset;
    return addend == 0u ? baseOffset : Binary(state, spv::OpIAdd, TypeU32(state), baseOffset, ConstantU32(state, addend));
}

RuntimeAddress guestAddress(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeAddressContext& prepared, std::uint32_t byte, std::uint32_t inBounds) {
    auto& state = context.state;
    if (!context.Memory(instruction).gpuDescriptor) return {byte, inBounds, byte};
    return {Binary(state, spv::OpIAdd, TypeScalarU64(state), prepared.gpuBase, Unary(state, spv::OpUConvert, TypeScalarU64(state), byte)), inBounds, byte};
}

RuntimeAddress addressWithContext(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, const RuntimeAddressContext& prepared, std::uint32_t componentOffset, std::uint32_t bytes) {
    if (context.Memory(instruction).kind == ResourceKind::ScalarBuffer) return scalarComponentAddress(context, instruction, resource, componentOffset, bytes);
    auto& state = context.state;
    const bool contiguous = componentOffset != 0u && contiguousElements(context.Memory(instruction));
    const auto offset = componentByteOffset(context, instruction, resource, componentOffset);
    const auto byte = contiguous ? byteWithContext(state, resource, prepared, componentByteOffset(context, instruction, resource, 0u), ConstantU32(state, componentOffset)) : byteWithContext(state, resource, prepared, offset);
    const auto size = ConstantU32(state, bytes);
    return guestAddress(context, instruction, prepared, byte, prepared.offsetSize != 0u ? offsetInBounds(state, offsetBound(state, prepared, size), offset) : elementInBounds(state, resource, prepared, offset, size));
}

RuntimeAddress address(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t componentOffset, std::uint32_t bytes) {
    return addressWithContext(context, instruction, resource, prepareAddressContext(context, instruction, resource), componentOffset, bytes);
}

std::array<RuntimeAddress, 4> dwordAddresses(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, std::uint32_t bytes) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    if (components == 1u) return {address(context, instruction, resource, 0u, bytes)};
    auto prepared = prepareAddressContext(context, instruction, resource);
    std::array<RuntimeAddress, 4> addresses{};
    if (context.Memory(instruction).kind == ResourceKind::ScalarBuffer) {
        for (std::uint32_t component = 0; component < components; ++component) addresses[component] = scalarComponentAddress(context, instruction, resource, component * 4u, bytes);
        return addresses;
    }
    prepareOffsetBound(context, instruction, resource, prepared);
    const auto bound = offsetBound(state, prepared, ConstantU32(state, bytes));
    const bool constantStep = !GcnGuestShaders();
    auto step = ConstantU32(state, 4u);
    if (constantStep && !contiguousElements(context.Memory(instruction))) step = Select(state, u32, resource.swizzle, Binary(state, spv::OpShiftLeftLogical, u32, prepared.indices, ConstantU32(state, 2u)), step);
    std::uint32_t byte = 0u;
    for (std::uint32_t component = 0; component < components; ++component) {
        const auto offset = componentByteOffset(context, instruction, resource, component * 4u);
        byte = component == 0u || !constantStep ? byteWithContext(state, resource, prepared, offset) : Binary(state, spv::OpIAdd, u32, byte, step);
        addresses[component] = guestAddress(context, instruction, prepared, byte, offsetInBounds(state, bound, offset));
    }
    return addresses;
}

std::uint32_t boundElements(SpirvEmitterState& state, std::uint32_t block, std::uint32_t addressableElements) {
    const auto length = state.module.AllocateId();
    state.module.AddFunction(spv::OpArrayLength, TypeU32(state), length, block, 0u);
    if (!state.exactRobustLoads) return length;
    const auto last = Binary(state, spv::OpISub, TypeU32(state), length, ConstantU32(state, 1u));
    return EmitAddU32(state, EmitGlsl<GLSLstd450UMin, IrType::U32>(state, last, ConstantU32(state, addressableElements - 1u)), ConstantU32(state, 1u));
}

std::uint32_t withoutWrap(SpirvEmitterState& state, std::uint32_t guest, std::uint32_t descriptorByte) {
    return Binary(state, spv::OpULessThanEqual, TypeBool(state), guest, descriptorByte);
}

MemoryResourceAccess directAccess(SpirvValueEmitContext& context, const IrValue& instruction, bool wide = false, bool plainLoad = false) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto variable = wide ? state.storageBufferU64Variable : plainLoad || state.storageBufferCoherentVariable == 0u ? state.storageBufferVariable : state.storageBufferCoherentVariable;
    if (variable == 0u) context.Fail(instruction, "direct buffer descriptor array is missing");
    const bool shared = state.bufferElementOverride != 0u;
    const auto element = shared ? 0x80000000u | state.bufferElementOverride : ResourceForDescriptor(state, DescriptorBindingKind::Buffers, memory.resource);
    MemoryResourceAccess access;
    access.kind = memory.kind;
    access.objectPointer = state.module.AllocateId();
    state.module.AddFunction(spv::OpAccessChain, wide ? TypeStorageBufferU64Pointer(state) : TypeStorageBufferPointer(state), access.objectPointer, variable, shared ? state.bufferElementOverride : ConstantU32(state, element));
    access.byteOffset = shared ? state.bufferByteOffsetOverride : state.memoryByteOffsets.at(element);
    access.memoryAccess = memory.coherent ? spv::MemoryAccessVolatileMask : 0u;
    {
        const bool inHelper = state.module.InHelperFunction();
        const bool topLevel = !inHelper && state.nestedRegionDepth == 0u && state.currentBlock != nullptr;
        const auto found = std::find_if(state.bufferLengths.begin(), state.bufferLengths.end(), [&](const auto& entry) {
            if (entry.variable != variable || entry.element != element || entry.inHelper != inHelper) return false;
            if (entry.label == state.currentLabel) return true;
            if (entry.block == state.currentBlock) return false;
            return !inHelper && entry.topLevel && state.currentBlock != nullptr && faultBlockDominates(state, entry.block, state.currentBlock);
        });
        if (found != state.bufferLengths.end()) access.length = found->length;
        else {
            access.length = boundElements(state, access.objectPointer, wide ? 0x20000000u : 0x40000000u);
            state.bufferLengths.push_back({variable, element, state.currentBlock, state.currentLabel, topLevel, inHelper, access.length});
        }
    }
    return access;
}

std::uint32_t descriptorMisalignment(SpirvValueEmitContext& context, const IrValue& instruction) {
    auto& state = context.state;
    if (state.bufferMisalignmentOverride != 0u) return state.bufferMisalignmentOverride;
    const auto* handle = instruction.Argument(0)->Resolve();
    if (handle->Opcode() != IrOpcode::GetBufferResource || handle->ArgumentCount() != 4u) context.Fail(instruction, "requires a runtime four-dword V#");
    if (const auto* cached = cachedFields(context, handle); cached != nullptr && cached->misalignment != 0u) return cached->misalignment;
    const auto u32 = TypeU32(state);
    auto high = context.Arg(*handle, 1u);
    if (GcnGuestShaders()) high = Binary(state, spv::OpBitwiseAnd, u32, high, ConstantU32(state, GcnBufferWord1Mask));
    const auto present = both(state, nonzero(state, context.Arg(*handle, 2u)), Binary(state, spv::OpLogicalOr, TypeBool(state), nonzero(state, context.Arg(*handle, 0u)), nonzero(state, field(state, high, 0u, 16u))));
    return Select(state, u32, present, EmitAndConstant(state, context.Arg(*handle, 0u), 3u), ConstantU32(state, 0u));
}

std::uint32_t baseMisalignment(SpirvValueEmitContext& context, const IrValue& instruction) {
    const auto& memory = context.Memory(instruction);
    if (memory.kind == ResourceKind::ScalarBuffer) return ConstantU32(context.state, 0u);
    auto& state = context.state;
    if (runtimeBufferAlignment(state, memory.resource)) return descriptorMisalignment(context, instruction);
    return state.module.SpecializationConstant(TypeU32(state), PipelineSpecialization::BufferBase + memory.resource * PipelineSpecialization::BufferWords + 3u, 0u);
}

std::uint32_t elementAligned(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t relative, std::uint32_t alignment) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto base = context.Memory(instruction).gpuDescriptor ? Unary(state, spv::OpUConvert, u32, resource.base) : baseMisalignment(context, instruction);
    const auto mask = Binary(state, spv::OpISub, u32, alignment, ConstantU32(state, 1u));
    return equal(state, Binary(state, spv::OpBitwiseAnd, u32, EmitAddU32(state, relative, base), mask), ConstantU32(state, 0u));
}

std::uint32_t genericAlignment(SpirvEmitterState& state, std::uint32_t packed, const std::array<std::uint32_t, 4>& bits) {
    const auto u32 = TypeU32(state);
    const auto four = ConstantU32(state, 4u);
    auto total = bits[0];
    for (std::uint32_t component = 1u; component < bits.size(); ++component) total = EmitAddU32(state, total, bits[component]);
    const auto element = Select(state, u32, packed, four, Binary(state, spv::OpShiftRightLogical, u32, total, ConstantU32(state, 3u)));
    const auto capped = Select(state, u32, Binary(state, spv::OpUGreaterThan, TypeBool(state), element, four), four, element);
    return Select(state, u32, equal(state, capped, ConstantU32(state, 0u)), ConstantU32(state, 1u), capped);
}

std::uint32_t directWordIndex(SpirvEmitterState& state, const MemoryResourceAccess& access, std::uint32_t address) {
    const auto relative = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
    const auto base = Binary(state, spv::OpShiftRightLogical, TypeU32(state), access.byteOffset, ConstantU32(state, 2u));
    return EmitAddU32(state, relative, base);
}

std::uint32_t readBuffer(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t address, std::uint32_t bits, std::uint32_t enable = 0u, const ScalarWordRange* range = nullptr, std::uint32_t usedBits = 0u) {
    if (context.Memory(instruction).gpuDescriptor) return EmitBdaRead(context, instruction, address, bits);
    auto& state = context.state;
    auto access = directAccess(context, instruction, false, !context.Memory(instruction).coherent);
    const auto index = directWordIndex(state, access, address);
    const bool aligned = AlignsRawDwordAddress(context, instruction) || context.Memory(instruction).kind == ResourceKind::ScalarBuffer;
    const auto load = [&](std::uint32_t word) {
        const auto value = state.module.AllocateId();
        const auto pointer = EmitMemoryElementPointer(state, access, word);
        if (access.memoryAccess != 0u) EmitCoherentLoad(state, value, pointer, access.memoryAccess);
        else state.module.AddFunction(spv::OpLoad, TypeU32(state), value, pointer);
        return value;
    };
    const auto extractBits = [&](std::uint32_t value) {
        if (bits != 32u) {
            const auto subwordShift = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), EmitAndConstant(state, address, 3u), ConstantU32(state, 3u));
            value = Binary(state, spv::OpShiftRightLogical, TypeU32(state), value, subwordShift);
            return EmitAndConstant(state, value, (1u << bits) - 1u);
        }
        return value;
    };
    const bool exact = state.exactRobustLoads && LoadsSelectable(state, access);
    if (range != nullptr) {
        const auto word = Binary(state, spv::OpShiftRightLogical, TypeU32(state), address, ConstantU32(state, 2u));
        if (exact) {
            const auto inRange = Binary(state, spv::OpULessThan, TypeBool(state), word, range->end);
            enable = enable != 0u ? both(state, enable, inRange) : inRange;
        } else {
            const auto base = Binary(state, spv::OpShiftRightLogical, TypeU32(state), access.byteOffset, ConstantU32(state, 2u));
            const auto end = Select(state, TypeU32(state), range->wholeBinding, ConstantU32(state, ~0u), EmitAddU32(state, base, range->end));
            access.length = EmitGlsl<GLSLstd450UMin, IrType::U32>(state, end, access.length);
        }
    }
    if (aligned) {
        if (exact) {
            const auto lowIndex = enable != 0u ? GuardedElementIndex(state, access, enable, index) : index;
            return extractBits(load(lowIndex));
        }
        const auto bounds = EmitMemoryElementInBounds(state, access, index);
        const auto inBounds = enable != 0u ? both(state, enable, bounds) : bounds;
        if (!LoadsSelectable(state, access)) {
            return EmitValueOrZeroIfCondition(state, inBounds, [&] { return extractBits(load(index)); });
        }
        const auto lowIndex = GuardedElementIndex(state, access, inBounds, index);
        const auto value = extractBits(load(lowIndex));
        return (access.memoryAccess & spv::MemoryAccessVolatileMask) != 0u || (state.requirements.readOnlyStorage && access.memoryAccess == 0u) ? value : EmitValueOrZero(state, inBounds, value);
    }
    const auto misalignment = baseMisalignment(context, instruction);
    const auto unaligned = nonzero(state, misalignment);
    const auto next = EmitAddU32(state, index, ConstantU32(state, 1u));
    const auto spansWords = [&] {
        const auto bytes = usedBits != 0u ? Binary(state, spv::OpShiftRightLogical, TypeU32(state), usedBits, ConstantU32(state, 3u)) : ConstantU32(state, bits / 8u);
        const auto end = EmitAddU32(state, EmitAddU32(state, misalignment, EmitAndConstant(state, address, 3u)), bytes);
        return both(state, unaligned, Binary(state, spv::OpUGreaterThan, TypeBool(state), end, ConstantU32(state, 4u)));
    };
    const auto spans = bits == 32u && usedBits == 0u ? unaligned : spansWords();
    const auto last = Select(state, TypeU32(state), spans, next, index);
    const auto bounds = exact ? 0u : EmitMemoryElementInBounds(state, access, last);
    const auto inBounds = exact ? 0u : (enable != 0u ? both(state, enable, bounds) : bounds);
    const auto shift = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), misalignment, ConstantU32(state, 3u));
    const auto combine = [&](std::uint32_t low, std::uint32_t high) {
        return extractBits(EmitOrU32(state, low, high));
    };
    const auto highShift = Binary(state, spv::OpISub, TypeU32(state), ConstantU32(state, 32u), shift);
    if (exact) {
        auto guard = enable;
        if (access.kind != ResourceKind::ScalarBuffer) {
            const auto nextFits = Binary(state, spv::OpLogicalOr, TypeBool(state), Unary(state, spv::OpLogicalNot, TypeBool(state), spans), EmitMemoryElementInBounds(state, access, next));
            guard = guard != 0u ? both(state, guard, nextFits) : nextFits;
        }
        const auto lowIndex = guard != 0u ? GuardedElementIndex(state, access, guard, index) : index;
        const auto highIndex = Select(state, TypeU32(state), guard != 0u ? both(state, guard, spans) : spans, next, lowIndex);
        const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), load(lowIndex), shift);
        const auto high = EmitValueOrZero(state, spans, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), load(highIndex), highShift));
        return combine(low, high);
    }
    if (!LoadsSelectable(state, access)) {
        return EmitValueOrZeroIfCondition(state, inBounds, [&] {
            const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), load(index), shift);
            const auto high = EmitValueOrZeroIfCondition(state, spans, [&] { return Binary(state, spv::OpShiftLeftLogical, TypeU32(state), load(next), highShift); });
            return combine(low, high);
        });
    }
    const auto lowIndex = GuardedElementIndex(state, access, inBounds, index);
    const auto highIndex = Select(state, TypeU32(state), both(state, inBounds, spans), next, lowIndex);
    const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), load(lowIndex), shift);
    const auto high = EmitValueOrZero(state, spans, Binary(state, spv::OpShiftLeftLogical, TypeU32(state), load(highIndex), highShift));
    const auto value = combine(low, high);
    return (access.memoryAccess & spv::MemoryAccessVolatileMask) != 0u || (state.requirements.readOnlyStorage && access.memoryAccess == 0u) ? value : EmitValueOrZero(state, inBounds, value);
}

std::uint32_t readBufferHalf(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t address, std::uint32_t enable) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto low = readBuffer(context, instruction, address, 16u, enable);
    const auto straddles = equal(state, EmitAndConstant(state, address, 3u), ConstantU32(state, 3u));
    const auto high = EmitValueOrZeroIfCondition(state, straddles, [&] { return readBuffer(context, instruction, EmitAddU32(state, address, ConstantU32(state, 1u)), 8u, enable); });
    const auto joined = EmitOrU32(state, EmitAndConstant(state, low, 0xffu), Binary(state, spv::OpShiftLeftLogical, u32, high, ConstantU32(state, 8u)));
    return Select(state, u32, straddles, joined, low);
}

std::uint32_t byteBuffers(SpirvEmitterState& state) {
    if (state.storageBufferU8Variable != 0u) return state.storageBufferU8Variable;
    if (std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(spv::CapabilityStorageBuffer8BitAccess)) == state.supportedCapabilities.end()) return 0u;
    const IrBindingLayout& layout = state.program.Metadata().bindings;
    const auto binding = std::find_if(layout.descriptors.begin(), layout.descriptors.end(), [](const IrDescriptorBinding& descriptor) { return descriptor.kind == DescriptorBindingKind::Buffers; });
    if (binding == layout.descriptors.end() || state.storageBufferVariable == 0u) return 0u;
    state.module.EmitCapability(spv::CapabilityStorageBuffer8BitAccess);
    state.module.EmitExtension("SPV_KHR_8bit_storage");
    const auto count = ConstantU32(state, static_cast<std::uint32_t>(binding->resources.size()));
    const auto type = state.module.Type(spv::OpTypeArray, TypeStorageBufferU8Block(state), count);
    const auto variable = state.module.DefineGlobalVariable(TypePointer(state, spv::StorageClassStorageBuffer, type), spv::StorageClassStorageBuffer);
    state.module.AddName(variable, "buffers_u8");
    const auto stage = state.program.Resources().stage;
    state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationDescriptorSet, state.fragmentDescriptorSet && stage == IrShaderStage::Pixel ? RuntimeAbi::FragmentDescriptorSet : RuntimeAbi::DescriptorSet);
    state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBinding, NativeBinding(stage, DescriptorBindingKind::Buffers));
    state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationAliased);
    if (!state.program.Info().bdaWrites && state.storageBufferU64Variable == 0u && state.storageBufferCoherentVariable == 0u) state.module.AddAnnotation(spv::OpDecorate, state.storageBufferVariable, spv::DecorationAliased);
    if (state.requirements.coherentBuffers) state.module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationCoherent);
    state.storageBufferU8Variable = variable;
    return variable;
}

void writeBuffer(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t address, std::uint32_t value, std::uint32_t bits = 32u, std::uint32_t enable = 0u) {
    if (context.Memory(instruction).gpuDescriptor) {
        EmitBdaWrite(context, instruction, address, value, bits);
        return;
    }
    auto& state = context.state;
    const auto access = directAccess(context, instruction);
    const auto u32 = TypeU32(state);
    const auto index = directWordIndex(state, access, address);
    const auto misalignment = AlignsRawDwordAddress(context, instruction) ? ConstantU32(state, 0u) : baseMisalignment(context, instruction);
    const auto unaligned = nonzero(state, misalignment);
    const auto next = EmitAddU32(state, index, ConstantU32(state, 1u));
    const auto last = Select(state, u32, unaligned, next, index);
    const auto bytes = bits != 32u ? byteBuffers(state) : 0u;
    if (bytes != 0u) {
        const auto element = state.bufferElementOverride != 0u ? state.bufferElementOverride : ConstantU32(state, ResourceForDescriptor(state, DescriptorBindingKind::Buffers, context.Memory(instruction).resource));
        const auto block = state.module.AllocateId();
        state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferU8Pointer(state), block, bytes, element);
        const auto length = boundElements(state, block, 0xffffffffu);
        const auto base = Binary(state, spv::OpShiftLeftLogical, u32, index, ConstantU32(state, 2u));
        const auto first = EmitAddU32(state, EmitAddU32(state, base, misalignment), EmitAndConstant(state, address, 3u));
        const auto width = ConstantU32(state, bits / 8u);
        const auto noWrap = both(state, Binary(state, spv::OpULessThanEqual, TypeBool(state), index, ConstantU32(state, 0x3fffffffu)), Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), first, base));
        const auto fits = both(state, Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), length, width), Binary(state, spv::OpULessThanEqual, TypeBool(state), first, Binary(state, spv::OpISub, u32, length, width)));
        EmitIfCondition(state, both(state, noWrap, fits), [&] {
            for (std::uint32_t byte = 0; byte < bits / 8u; ++byte) {
                const auto pointer = state.module.AllocateId();
                state.module.AddFunction(spv::OpAccessChain, TypeStorageBufferU8ElementPointer(state), pointer, block, ConstantU32(state, 0u), EmitAddU32(state, first, ConstantU32(state, byte)));
                const auto shifted = byte == 0u ? value : Binary(state, spv::OpShiftRightLogical, u32, value, ConstantU32(state, byte * 8u));
                const auto stored = Unary(state, spv::OpUConvert, TypeU8(state), shifted);
                if (access.memoryAccess != 0u) state.module.AddFunction(spv::OpStore, pointer, stored, access.memoryAccess);
                else state.module.AddFunction(spv::OpStore, pointer, stored);
            }
        });
        return;
    }
    const auto update = [&](std::uint32_t word, std::uint32_t wordMask, std::uint32_t replacement) {
        AtomicUpdate(state, EmitMemoryElementPointer(state, access, word), access.kind, [&](std::uint32_t old) {
            return EmitOrU32(state, Binary(state, spv::OpBitwiseAnd, u32, old, Unary(state, spv::OpNot, u32, wordMask)), replacement);
        });
    };
    const auto split = [&](std::uint32_t low, std::uint32_t high, std::uint32_t shift, std::uint32_t mask, std::uint32_t masked) {
        update(low, Binary(state, spv::OpShiftLeftLogical, u32, mask, shift), Binary(state, spv::OpShiftLeftLogical, u32, masked, shift));
        const auto remaining = Binary(state, spv::OpISub, u32, ConstantU32(state, 32u), shift);
        update(high, Binary(state, spv::OpShiftRightLogical, u32, mask, remaining), Binary(state, spv::OpShiftRightLogical, u32, masked, remaining));
    };
    if (bits != 32u) {
        const auto position = EmitAddU32(state, misalignment, EmitAndConstant(state, address, 3u));
        const auto wordOf = [&](std::uint32_t byte) { return EmitAddU32(state, index, Binary(state, spv::OpShiftRightLogical, u32, byte, ConstantU32(state, 2u))); };
        const auto firstWord = wordOf(position);
        const auto lastWord = wordOf(EmitAddU32(state, position, ConstantU32(state, (bits + 7u) / 8u - 1u)));
        EmitIfCondition(state, EmitMemoryElementInBounds(state, access, lastWord), [&] {
            const auto mask = ConstantU32(state, (1u << bits) - 1u);
            const auto masked = Binary(state, spv::OpBitwiseAnd, u32, value, mask);
            const auto shift = Binary(state, spv::OpShiftLeftLogical, u32, EmitAndConstant(state, position, 3u), ConstantU32(state, 3u));
            const auto spans = Binary(state, spv::OpINotEqual, TypeBool(state), firstWord, lastWord);
            EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), spans), [&] {
                update(firstWord, Binary(state, spv::OpShiftLeftLogical, u32, mask, shift), Binary(state, spv::OpShiftLeftLogical, u32, masked, shift));
            });
            EmitIfCondition(state, spans, [&] { split(firstWord, lastWord, shift, mask, masked); });
        });
        return;
    }
    const auto store = [&](std::uint32_t word) {
        const auto pointer = EmitMemoryElementPointer(state, access, word);
        if (access.memoryAccess != 0u) state.module.AddFunction(spv::OpStore, pointer, value, access.memoryAccess);
        else state.module.AddFunction(spv::OpStore, pointer, value);
    };
    const auto unalignedStore = [&] { split(index, next, Binary(state, spv::OpShiftLeftLogical, u32, misalignment, ConstantU32(state, 3u)), ConstantU32(state, 0xffffffffu), value); };
    if (enable != 0u) {
        const auto inBounds = both(state, enable, EmitMemoryElementInBounds(state, access, last));
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), [&] {
            if (LoadsSelectable(state, access)) store(GuardedElementIndex(state, access, inBounds, index));
            else EmitIfCondition(state, inBounds, [&] { store(index); });
        });
        EmitIfCondition(state, unaligned, [&] { EmitIfCondition(state, inBounds, unalignedStore); });
        return;
    }
    EmitIfCondition(state, EmitMemoryElementInBounds(state, access, last), [&] {
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), [&] { store(index); });
        EmitIfCondition(state, unaligned, unalignedStore);
    });
}

std::uint32_t composite(SpirvEmitterState& state, std::uint32_t components, const std::array<std::uint32_t, 4>& values) {
    if (components == 1u) return values[0];
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> words{spv::OpCompositeConstruct, TypeU32Composite(state, components), result};
    words.insert(words.end(), values.begin(), values.begin() + components);
    state.module.AddFunction(words);
    return result;
}

std::uint32_t storeData(SpirvValueEmitContext& context, const IrValue& instruction) {
    return context.Arg(instruction, instruction.ArgumentCount() - 2u);
}

std::array<std::uint32_t, 4> storeValues(SpirvEmitterState& state, std::uint32_t data, std::uint32_t components) {
    std::array<std::uint32_t, 4> result{};
    for (std::uint32_t component = 0; component < components; ++component) {
        result[component] = data;
        if (components != 1u) {
            result[component] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), result[component], data, component);
        }
    }
    return result;
}

std::uint32_t storeChannelSource(SpirvValueEmitContext& context, std::uint32_t selector, const std::array<std::uint32_t, 4>& slots, std::uint32_t one, bool reversed) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    auto value = Select(state, u32, equal(state, selector, ConstantU32(state, 1u)), one, ConstantU32(state, 0u));
    for (std::uint32_t index = 0; index < 4u; ++index) {
        value = Select(state, u32, equal(state, selector, ConstantU32(state, 4u + index)), slots[reversed ? 3u - index : index], value);
    }
    return value;
}

std::array<std::uint32_t, 4> storeChannels(SpirvValueEmitContext& context, const SpirvBufferFormatInfo& info, const std::array<std::uint32_t, 4>& selectors, const std::array<std::uint32_t, 4>& slots, std::uint32_t one) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto pick = [&](std::uint32_t condition, std::uint32_t yes, std::uint32_t no) { return Select(state, u32, condition, yes, no); };
    const auto names = [&](std::uint32_t selector) { return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, selector, constant(4u)), constant(0u)); };
    std::array<std::uint32_t, 4> result{};
    if (info.componentCount == 1u) {
        result[0] = pick(equal(state, selectors[0], constant(4u)), slots[0], slots[3]);
        return result;
    }
    const auto xIsX = equal(state, selectors[0], constant(4u));
    if (info.componentCount == 2u) {
        const auto yNames = names(selectors[1]);
        const auto zConstant = Unary(state, spv::OpLogicalNot, boolean, names(selectors[2]));
        const auto pair = both(state, yNames, zConstant);
        const auto neither = both(state, Unary(state, spv::OpLogicalNot, boolean, yNames), zConstant);
        result[0] = pick(xIsX, slots[0], pick(neither, slots[0], pick(pair, slots[1], slots[3])));
        result[1] = pick(xIsX, pick(pair, slots[1], slots[3]), pick(neither, slots[3], slots[0]));
        return result;
    }
    if (info.componentCount == 3u) {
        for (std::uint32_t component = 0; component < 3u; ++component) result[component] = storeChannelSource(context, selectors[component], slots, one, false);
        return result;
    }
    if (info.componentCount == 4u) {
        const auto own = equal(state, selectors[1], constant(5u));
        for (std::uint32_t component = 0; component < 4u; ++component) {
            result[component] = pick(own, storeChannelSource(context, selectors[component], slots, one, false), storeChannelSource(context, selectors[3u - component], slots, one, true));
        }
        return result;
    }
    return slots;
}

std::array<std::uint32_t, 4> storeChannelsRuntime(SpirvValueEmitContext& context, std::uint32_t count, std::uint32_t one, const std::array<std::uint32_t, 4>& selectors, const std::array<std::uint32_t, 4>& slots) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto pick = [&](std::uint32_t condition, std::uint32_t yes, std::uint32_t no) { return Select(state, u32, condition, yes, no); };
    const auto names = [&](std::uint32_t selector) { return Binary(state, spv::OpINotEqual, boolean, Binary(state, spv::OpBitwiseAnd, u32, selector, constant(4u)), constant(0u)); };
    const auto xIsX = equal(state, selectors[0], constant(4u));
    const auto yNames = names(selectors[1]);
    const auto zConstant = Unary(state, spv::OpLogicalNot, boolean, names(selectors[2]));
    const auto pair = both(state, yNames, zConstant);
    const auto neither = both(state, Unary(state, spv::OpLogicalNot, boolean, yNames), zConstant);
    const std::array<std::uint32_t, 2> two{pick(xIsX, slots[0], pick(neither, slots[0], pick(pair, slots[1], slots[3]))), pick(xIsX, pick(pair, slots[1], slots[3]), pick(neither, slots[3], slots[0]))};
    const auto isOne = equal(state, count, constant(1u));
    const auto isTwo = equal(state, count, constant(2u));
    const auto reversed = both(state, equal(state, count, constant(4u)), Binary(state, spv::OpINotEqual, boolean, selectors[1], constant(5u)));
    std::array<std::uint32_t, 4> result{};
    for (std::uint32_t component = 0; component < 4u; ++component) {
        auto value = pick(reversed, storeChannelSource(context, selectors[3u - component], slots, one, true), storeChannelSource(context, selectors[component], slots, one, false));
        if (component < 2u) value = pick(isTwo, two[component], value);
        if (component == 0u) value = pick(isOne, pick(xIsX, slots[0], slots[3]), value);
        result[component] = value;
    }
    return result;
}

std::uint32_t formatted(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, const SpirvBufferFormatInfo& info, std::uint32_t components, bool store, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    std::array<std::uint32_t, 4> values{};
    std::array<std::uint32_t, 4> selectors{};
    std::array<std::uint32_t, 4> selected{};
    std::array<RuntimeAddress, 4> addresses{};
    auto inBounds = ConstantBool(state, true);
    auto reserved = ConstantBool(state, false);
    const bool ownChannels = !memory.typed && !store && !GcnGuestShaders();
    for (std::uint32_t output = 0; output < components; ++output) {
        selectors[output] = memory.typed ? ConstantU32(state, output < info.componentCount ? 4u + output : 0u) : field(state, resource.word3, output * 3u, 3u);
        if (ownChannels) {
            const auto own = equal(state, selectors[output], ConstantU32(state, 2u));
            if (output >= info.componentCount) reserved = Binary(state, spv::OpLogicalOr, TypeBool(state), reserved, own);
            selectors[output] = Select(state, u32, own, ConstantU32(state, output < info.componentCount ? 4u + output : 0u), selectors[output]);
        }
        selected[output] = Binary(state, spv::OpUMod, u32, Binary(state, spv::OpISub, u32, selectors[output], ConstantU32(state, 4u)), ConstantU32(state, info.componentCount));
    }
    if (ownChannels && memory.gpuDescriptor && components > info.componentCount) faultIf(context, instruction, reserved, resource.base, 0u, BdaAbi::FaultReason::InvalidDescriptor);
    auto prepared = prepareAddressContext(context, instruction, resource);
    prepareOffsetBound(context, instruction, resource, prepared);
    std::array<std::uint32_t, 4> required{};
    for (std::uint32_t component = 0; component < info.componentCount; ++component) {
        required[component] = ConstantBool(state, store);
        if (!store) {
            for (std::uint32_t output = 0; output < components; ++output) {
                const auto fromMemory = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), selectors[output], ConstantU32(state, 4u));
                required[component] = Binary(state, spv::OpLogicalOr, TypeBool(state), required[component], both(state, fromMemory, equal(state, selected[output], ConstantU32(state, component))));
            }
        }
        addresses[component] = addressWithContext(context, instruction, resource, prepared, GetFormatComponentByteOffset(info, component), info.packedBitfield ? 4u : info.componentBits[component] / 8u);
        inBounds = both(state, inBounds, Binary(state, spv::OpLogicalOr, TypeBool(state), Unary(state, spv::OpLogicalNot, TypeBool(state), required[component]), addresses[component].inBounds));
    }
    if (const auto alignment = std::min(info.byteSize, 4u); alignment > 1u) inBounds = both(state, inBounds, elementAligned(context, instruction, resource, addresses[0].relative, ConstantU32(state, alignment)));
    if (store) {
        const auto values = storeValues(state, data, components);
        EmitIfCondition(state, inBounds, [&] {
            auto packed = ConstantU32(state, 0u);
            std::array<std::uint32_t, 4> slots{};
            for (std::uint32_t component = 0; component < 4u; ++component) slots[component] = component < components ? values[component] : ConstantU32(state, 0u);
            auto channels = slots;
            if (!memory.typed) {
                std::array<std::uint32_t, 4> channelSelectors{};
                for (std::uint32_t index = 0; index < 4u; ++index) channelSelectors[index] = field(state, resource.word3, index * 3u, 3u);
                const bool integer = info.type == SpirvFormatComponentType::Uint || info.type == SpirvFormatComponentType::Sint;
                channels = storeChannels(context, info, channelSelectors, slots, ConstantU32(state, integer ? 1u : memory.d16 ? 0x3c00u : 0x3f800000u));
            }
            for (std::uint32_t component = 0; component < info.componentCount; ++component) {
                const auto encoded = memory.typed && component >= components ? ConstantU32(state, 0u) : memory.d16 ? EmitD16StoreComponent(state, info, component, channels[component]) : EmitFormatStoreComponent(state, info, component, channels[component]);
                if (info.packedBitfield) {
                    packed = EmitOrU32(state, packed, Binary(state, spv::OpShiftLeftLogical, u32, EmitAndConstant(state, encoded, (1u << info.componentBits[component]) - 1u), ConstantU32(state, info.componentBitOffset[component])));
                } else {
                    writeBuffer(context, instruction, addresses[component].guest, encoded, info.componentBits[component]);
                }
            }
            if (info.packedBitfield) writeBuffer(context, instruction, addresses[0].guest, packed);
        });
        return ConstantU32(state, 0u);
    }
    for (std::uint32_t component = 0; component < info.componentCount; ++component) {
        values[component] = EmitValueOrZeroIfCondition(state, both(state, inBounds, required[component]), [&] {
            const auto bits = info.componentBits[component];
            auto raw = readBuffer(context, instruction, addresses[component].guest, info.packedBitfield ? 32u : bits);
            if (bits != 32u) {
                const auto signedType = IsSignedFormatComponent(info.type);
                const auto type = signedType ? TypeI32(state) : u32;
                const auto input = signedType ? Unary(state, spv::OpBitcast, type, raw) : raw;
                raw = state.module.AllocateId();
                state.module.AddFunction(signedType ? spv::OpBitFieldSExtract : spv::OpBitFieldUExtract, type, raw, input, ConstantU32(state, info.packedBitfield ? info.componentBitOffset[component] : 0u), ConstantU32(state, bits));
                if (signedType) raw = Unary(state, spv::OpBitcast, u32, raw);
            }
            return memory.d16 ? EmitD16FormatComponent(state, info, component, raw) : NormalizeFormatComponent(state, info, component, raw);
        });
    }
    const bool integer = info.type == SpirvFormatComponentType::Uint || info.type == SpirvFormatComponentType::Sint;
    const auto one = ConstantU32(state, integer ? 1u : memory.d16 ? 0x3c00u : 0x3f800000u);
    std::array<std::uint32_t, 4> outputs{};
    for (std::uint32_t output = 0; output < components; ++output) {
        auto value = values[0];
        for (std::uint32_t component = 1; component < info.componentCount; ++component) value = Select(state, u32, equal(state, selected[output], ConstantU32(state, component)), values[component], value);
        value = Select(state, u32, equal(state, selectors[output], ConstantU32(state, 1u)), one, value);
        outputs[output] = Select(state, u32, equal(state, selectors[output], ConstantU32(state, 0u)), ConstantU32(state, 0u), value);
    }
    return composite(state, components, outputs);
}

std::vector<std::array<std::uint32_t, 3>> formatEntries(std::uint32_t formats) {
    std::vector<std::array<std::uint32_t, 3>> entries(formats + 1u);
    for (std::uint32_t index = 1; index <= formats; ++index) {
        auto& entry = entries[index];
        const auto info = GetFormatInfo(static_cast<IrBufferFormat>(index));
        entry[0] = info.componentCount | (info.packedBitfield ? 8u : 0u) | (static_cast<std::uint32_t>(info.type) << 4u);
        for (std::uint32_t component = 0; component < info.componentCount; ++component) {
            entry[0] |= info.componentBits[component] << (8u + component * 6u);
            entry[1] |= GetFormatComponentByteOffset(info, component) << (component * 8u);
            entry[2] |= info.componentBitOffset[component] << (component * 8u);
        }
    }
    return entries;
}

bool privateFormatTable() {
    static const bool enabled = std::getenv("APS5_PRIVATE_BUFFER_FORMAT_TABLE") != nullptr;
    return enabled;
}

std::uint32_t formatTable(SpirvEmitterState& state, std::uint32_t formats) {
    if (state.bufferFormatTable != 0u) return state.bufferFormatTable;
    const auto u32 = TypeU32(state);
    const auto arrayType = state.module.Type(spv::OpTypeArray, u32, ConstantU32(state, 3u * (formats + 1u)));
    std::vector<std::uint32_t> elements;
    for (const auto& entry : formatEntries(formats)) {
        for (const auto word : entry) elements.push_back(ConstantU32(state, word));
    }
    const auto table = state.module.Constant(spv::OpConstantComposite, arrayType, elements);
    state.bufferFormatTable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, arrayType), spv::StorageClassPrivate, table);
    return state.bufferFormatTable;
}

std::array<std::uint32_t, 3> formatWords(SpirvEmitterState& state, std::uint32_t format, std::uint32_t formats, std::uint32_t words = 3u) {
    const auto u32 = TypeU32(state);
    std::array<std::uint32_t, 3> result{};
    if (privateFormatTable()) {
        const auto table = formatTable(state, formats);
        for (std::uint32_t word = 0; word < words; ++word) {
            const auto pointer = state.module.AllocateId();
            state.module.AddFunction(spv::OpAccessChain, TypePointer(state, spv::StorageClassPrivate, u32), pointer, table, Binary(state, spv::OpIAdd, u32, Binary(state, spv::OpIMul, u32, format, ConstantU32(state, 3u)), ConstantU32(state, word)));
            result[word] = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, u32, result[word], pointer);
        }
        return result;
    }
    const auto entries = formatEntries(formats);
    std::vector<std::uint32_t> odd;
    for (std::size_t span = 1u; span < entries.size(); span <<= 1u) odd.push_back(nonzero(state, Binary(state, spv::OpBitwiseAnd, u32, format, ConstantU32(state, static_cast<std::uint32_t>(span)))));
    for (std::uint32_t word = 0; word < words; ++word) {
        std::vector<std::uint32_t> values;
        values.reserve(std::size_t{1} << odd.size());
        for (std::size_t index = 0; index < (std::size_t{1} << odd.size()); ++index) values.push_back(ConstantU32(state, index < entries.size() ? entries[index][word] : 0u));
        for (const auto condition : odd) {
            std::vector<std::uint32_t> halves;
            for (std::size_t pair = 0; pair < values.size(); pair += 2u) halves.push_back(values[pair] == values[pair + 1u] ? values[pair] : Select(state, u32, condition, values[pair + 1u], values[pair]));
            values = std::move(halves);
        }
        result[word] = values.front();
    }
    return result;
}

std::uint32_t genericFormattedStore(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, std::uint32_t format, std::uint32_t formats, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto [layout, byteOffsets, bitOffsets] = formatWords(state, format, formats);
    const auto componentCount = field(state, layout, 0u, 3u);
    const auto packed = nonzero(state, field(state, layout, 3u, 1u));
    const auto type = field(state, layout, 4u, 4u);
    std::array<std::uint32_t, 4> bits{};
    std::array<RuntimeAddress, 4> addresses{};
    auto inBounds = ConstantBool(state, true);
    for (std::uint32_t component = 0; component < 4u; ++component) {
        const auto active = Binary(state, spv::OpULessThan, boolean, constant(component), componentCount);
        bits[component] = field(state, layout, 8u + component * 6u, 6u);
        const auto componentOffset = field(state, byteOffsets, component * 8u, 8u);
        const auto start = resource.offset != 0u ? resource.offset : EmitAddU32(state, context.Arg(instruction, 2u), constant(memory.offset));
        const auto offset = contiguousElements(memory) ? start : EmitAddU32(state, start, componentOffset);
        const auto bytes = Select(state, u32, packed, constant(4u), Binary(state, spv::OpShiftRightLogical, u32, bits[component], constant(3u)));
        addresses[component] = byteAddress(context, instruction, resource, offset, bytes, contiguousElements(memory) ? componentOffset : 0u);
        const auto relative = addresses[component].guest;
        addresses[component].guest = EmitValueIfElse(state, active, u64, [&] {
            return Binary(state, spv::OpIAdd, u64, resource.base, Unary(state, spv::OpUConvert, u64, relative));
        }, [&] { return BdaConstant(state, 0u); });
        inBounds = Select(state, boolean, active, both(state, inBounds, addresses[component].inBounds), inBounds);
    }
    inBounds = both(state, inBounds, elementAligned(context, instruction, resource, addresses[0].relative, genericAlignment(state, packed, bits)));
    const auto values = storeValues(state, data, components);
    std::array<std::uint32_t, 4> slots{};
    for (std::uint32_t component = 0; component < 4u; ++component) slots[component] = component < components ? values[component] : constant(0u);
    std::array<std::uint32_t, 4> selectors{};
    for (std::uint32_t index = 0; index < 4u; ++index) selectors[index] = field(state, resource.word3, index * 3u, 3u);
    const auto integer = Binary(state, spv::OpLogicalOr, boolean, equal(state, type, constant(static_cast<std::uint32_t>(SpirvFormatComponentType::Uint))), equal(state, type, constant(static_cast<std::uint32_t>(SpirvFormatComponentType::Sint))));
    const auto one = Select(state, u32, integer, constant(1u), constant(memory.d16 ? 0x3c00u : 0x3f800000u));
    const auto channels = storeChannelsRuntime(context, componentCount, one, selectors, slots);
    EmitIfCondition(state, inBounds, [&] {
        std::array<std::uint32_t, 4> encoded{};
        auto packedValue = constant(0u);
        for (std::uint32_t component = 0; component < 4u; ++component) {
            encoded[component] = constant(0u);
            std::vector<std::pair<SpirvFormatComponentType, std::uint32_t>> conversions;
            for (std::uint32_t index = 1u; index <= formats; ++index) {
                const auto info = GetFormatInfo(static_cast<IrBufferFormat>(index));
                if (component >= info.componentCount) continue;
                const std::pair<SpirvFormatComponentType, std::uint32_t> key{info.type, info.componentBits[component]};
                if (std::find(conversions.begin(), conversions.end(), key) == conversions.end()) conversions.push_back(key);
            }
            for (const auto& [conversionType, conversionBits] : conversions) {
                SpirvBufferFormatInfo info{};
                info.type = conversionType;
                info.componentCount = 1u;
                info.componentBits[0] = conversionBits;
                const auto value = memory.d16 ? EmitD16StoreComponent(state, info, 0u, channels[component]) : EmitFormatStoreComponent(state, info, 0u, channels[component]);
                const auto matches = both(state, equal(state, type, constant(static_cast<std::uint32_t>(conversionType))), equal(state, bits[component], constant(conversionBits)));
                encoded[component] = Select(state, u32, matches, value, encoded[component]);
            }
            const auto mask = Binary(state, spv::OpISub, u32, Binary(state, spv::OpShiftLeftLogical, u32, constant(1u), EmitAndConstant(state, bits[component], 31u)), constant(1u));
            const auto masked = Binary(state, spv::OpBitwiseAnd, u32, encoded[component], mask);
            packedValue = EmitOrU32(state, packedValue, Binary(state, spv::OpShiftLeftLogical, u32, masked, field(state, bitOffsets, component * 8u, 8u)));
        }
        const auto vector = TypeU32Vector(state, 4u);
        const auto storedValues = state.module.AllocateId();
        const auto widths = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, vector, storedValues, Select(state, u32, packed, packedValue, encoded[0]), encoded[1], encoded[2], encoded[3]);
        state.module.AddFunction(spv::OpCompositeConstruct, vector, widths, Select(state, u32, packed, constant(32u), bits[0]), bits[1], bits[2], bits[3]);
        const auto count = Select(state, u32, packed, constant(1u), componentCount);
        const auto entry = state.currentLabel;
        const auto header = state.module.AllocateId();
        const auto body = state.module.AllocateId();
        const auto continuation = state.module.AllocateId();
        const auto merge = state.module.AllocateId();
        const auto component = state.module.AllocateId();
        const auto nextComponent = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, header);
        state.module.AddFunction(spv::OpPhi, u32, component, constant(0u), entry, nextComponent, continuation);
        const auto more = Binary(state, spv::OpULessThan, boolean, component, count);
        state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlMaskNone);
        state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
        EmitLabel(state, body);
        const auto value = state.module.AllocateId();
        const auto width = state.module.AllocateId();
        state.module.AddFunction(spv::OpVectorExtractDynamic, u32, value, storedValues, component);
        state.module.AddFunction(spv::OpVectorExtractDynamic, u32, width, widths, component);
        auto guest = addresses[0].guest;
        for (std::uint32_t index = 1u; index < 4u; ++index) guest = Select(state, u64, equal(state, component, constant(index)), addresses[index].guest, guest);
        for (const auto storeBits : {8u, 16u, 32u}) {
            EmitIfCondition(state, equal(state, width, constant(storeBits)), [&] { writeBuffer(context, instruction, guest, value, storeBits); });
        }
        state.module.AddFunction(spv::OpBranch, continuation);
        EmitLabel(state, continuation);
        state.module.AddFunction(spv::OpIAdd, u32, nextComponent, component, constant(1u));
        state.module.AddFunction(spv::OpBranch, header);
        EmitLabel(state, merge);
    });
    return constant(0u);
}

std::uint32_t genericFormattedLoad(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, std::uint32_t format, std::uint32_t formats) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto constant = [&](std::uint32_t value) { return ConstantU32(state, value); };
    const auto [layout, byteOffsets, bitOffsets] = formatWords(state, format, formats);
    const auto componentCount = field(state, layout, 0u, 3u);
    const auto packed = nonzero(state, field(state, layout, 3u, 1u));
    const auto type = field(state, layout, 4u, 4u);
    const auto isType = [&](SpirvFormatComponentType value) { return equal(state, type, constant(static_cast<std::uint32_t>(value))); };
    const auto signedType = Binary(state, spv::OpLogicalOr, boolean, isType(SpirvFormatComponentType::Sint), Binary(state, spv::OpLogicalOr, boolean, isType(SpirvFormatComponentType::Snorm), isType(SpirvFormatComponentType::Sscaled)));
    const auto integer = Binary(state, spv::OpLogicalOr, boolean, isType(SpirvFormatComponentType::Uint), isType(SpirvFormatComponentType::Sint));
    std::array<std::uint32_t, 4> bits{};
    std::array<std::uint32_t, 4> active{};
    for (std::uint32_t component = 0; component < 4u; ++component) {
        bits[component] = field(state, layout, 8u + component * 6u, 6u);
        active[component] = Binary(state, spv::OpULessThan, boolean, constant(component), componentCount);
    }
    std::array<std::uint32_t, 4> selectors{};
    std::array<std::uint32_t, 4> selected{};
    for (std::uint32_t output = 0; output < components; ++output) {
        selectors[output] = field(state, resource.word3, output * 3u, 3u);
        if (!GcnGuestShaders()) {
            const auto own = equal(state, selectors[output], constant(2u));
            const auto ownSelector = Select(state, u32, Binary(state, spv::OpULessThan, boolean, constant(output), componentCount), constant(4u + output), constant(0u));
            selectors[output] = Select(state, u32, own, ownSelector, selectors[output]);
        }
        selected[output] = Binary(state, spv::OpUMod, u32, Binary(state, spv::OpISub, u32, selectors[output], constant(4u)), componentCount);
    }
    std::array<std::uint32_t, 4> required{};
    std::array<RuntimeAddress, 4> addresses{};
    auto inBounds = ConstantBool(state, true);
    for (std::uint32_t component = 0; component < 4u; ++component) {
        required[component] = ConstantBool(state, false);
        for (std::uint32_t output = 0; output < components; ++output) {
            const auto fromMemory = Binary(state, spv::OpUGreaterThanEqual, boolean, selectors[output], constant(4u));
            required[component] = Binary(state, spv::OpLogicalOr, boolean, required[component], both(state, fromMemory, equal(state, selected[output], constant(component))));
        }
        required[component] = Select(state, boolean, active[component], required[component], ConstantBool(state, false));
        const auto componentOffset = field(state, byteOffsets, component * 8u, 8u);
        const auto bytes = Select(state, u32, packed, constant(4u), Binary(state, spv::OpShiftRightLogical, u32, bits[component], constant(3u)));
        const auto start = resource.offset != 0u ? resource.offset : Binary(state, spv::OpIAdd, u32, context.Arg(instruction, 2u), constant(memory.offset));
        const auto offset = contiguousElements(memory) ? start : Binary(state, spv::OpIAdd, u32, start, componentOffset);
        addresses[component] = byteAddress(context, instruction, resource, offset, bytes, contiguousElements(memory) ? componentOffset : 0u);
        if (memory.gpuDescriptor) {
            const auto u64 = TypeScalarU64(state);
            addresses[component].guest = Binary(state, spv::OpIAdd, u64, resource.base, Unary(state, spv::OpUConvert, u64, addresses[component].guest));
        }
        inBounds = Select(state, boolean, required[component], both(state, inBounds, addresses[component].inBounds), inBounds);
    }
    inBounds = both(state, inBounds, elementAligned(context, instruction, resource, addresses[0].relative, genericAlignment(state, packed, bits)));
    const auto vector = TypeU32Vector(state, 4u);
    const auto addressType = memory.gpuDescriptor ? TypeScalarU64(state) : u32;
    const auto bitsVector = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, vector, bitsVector, bits[0], bits[1], bits[2], bits[3]);
    std::array<std::uint32_t, 4> wanted{};
    for (std::uint32_t component = 0; component < 4u; ++component) wanted[component] = Select(state, u32, Select(state, boolean, required[component], inBounds, ConstantBool(state, false)), constant(1u), constant(0u));
    const auto wantedVector = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeConstruct, vector, wantedVector, wanted[0], wanted[1], wanted[2], wanted[3]);
    std::vector<std::pair<SpirvFormatComponentType, std::uint32_t>> conversions;
    for (std::uint32_t index = 1; index <= formats; ++index) {
        const auto info = GetFormatInfo(static_cast<IrBufferFormat>(index));
        for (std::uint32_t component = 0; component < info.componentCount; ++component) {
            const std::pair<SpirvFormatComponentType, std::uint32_t> key{info.type, memory.d16 || info.type == SpirvFormatComponentType::Float ? info.componentBits[component] : 0u};
            if (std::find(conversions.begin(), conversions.end(), key) == conversions.end()) conversions.push_back(key);
        }
    }
    const auto loopEntry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto component = state.module.AllocateId();
    const auto nextComponent = state.module.AllocateId();
    const auto collected = state.module.AllocateId();
    const auto inserted = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, component, constant(0u), loopEntry, nextComponent, continuation);
    state.module.AddFunction(spv::OpPhi, vector, collected, ConstantU32CompositeZero(state, 4u), loopEntry, inserted, continuation);
    const auto more = Binary(state, spv::OpULessThan, boolean, component, constant(4u));
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
    EmitLabel(state, body);
    const auto componentBits = state.module.AllocateId();
    state.module.AddFunction(spv::OpVectorExtractDynamic, u32, componentBits, bitsVector, component);
    const auto componentWanted = state.module.AllocateId();
    state.module.AddFunction(spv::OpVectorExtractDynamic, u32, componentWanted, wantedVector, component);
    auto guest = addresses[0].guest;
    for (std::uint32_t index = 1u; index < 4u; ++index) guest = Select(state, addressType, equal(state, component, constant(index)), addresses[index].guest, guest);
    const auto value = EmitValueOrZeroIfCondition(state, nonzero(state, componentWanted), [&] {
        const auto width = Select(state, u32, packed, constant(32u), componentBits);
        const auto dword = equal(state, width, constant(32u));
        const auto raw = memory.gpuDescriptor
            ? EmitValueIfElse(state, dword, u32, [&] { return readBuffer(context, instruction, guest, 32u); }, [&] {
                return EmitBdaReadBytes(context, instruction, guest, Binary(state, spv::OpShiftRightLogical, u32, width, constant(3u)));
            })
            : Binary(state, spv::OpShiftRightLogical, u32, readBuffer(context, instruction, guest, 32u, 0u, nullptr, width), Select(state, u32, dword, constant(0u), Binary(state, spv::OpShiftLeftLogical, u32, EmitAndConstant(state, guest, 3u), constant(3u))));
        const auto bitOffset = Select(state, u32, packed, EmitBitFieldUExtract(state, bitOffsets, Binary(state, spv::OpIMul, u32, component, constant(8u)), constant(8u)), constant(0u));
        const auto unsignedField = EmitBitFieldUExtract(state, raw, bitOffset, componentBits);
        const auto signedField = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitFieldSExtract, TypeI32(state), signedField, Unary(state, spv::OpBitcast, TypeI32(state), raw), bitOffset, componentBits);
        const auto extracted = Select(state, u32, equal(state, componentBits, constant(32u)), raw, Select(state, u32, signedType, Unary(state, spv::OpBitcast, u32, signedField), unsignedField));
        auto converted = constant(0u);
        for (const auto& [conversionType, conversionBits] : conversions) {
            if (conversionBits == 0u) {
                converted = Select(state, u32, isType(conversionType), NormalizeFormatComponentWidth(state, conversionType, componentBits, extracted), converted);
                continue;
            }
            SpirvBufferFormatInfo info{};
            info.type = conversionType;
            info.componentCount = 1u;
            info.componentBits[0] = conversionBits;
            const auto candidate = memory.d16 ? EmitD16FormatComponent(state, info, 0u, extracted) : NormalizeFormatComponent(state, info, 0u, extracted);
            converted = Select(state, u32, both(state, isType(conversionType), equal(state, componentBits, constant(conversionBits))), candidate, converted);
        }
        return converted;
    });
    state.module.AddFunction(spv::OpVectorInsertDynamic, vector, inserted, collected, value, component);
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, nextComponent, component, constant(1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t index = 0; index < 4u; ++index) {
        values[index] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, values[index], collected, index);
    }
    const auto one = Select(state, u32, integer, constant(1u), constant(memory.d16 ? 0x3c00u : 0x3f800000u));
    std::array<std::uint32_t, 4> outputs{};
    for (std::uint32_t output = 0; output < components; ++output) {
        auto value = values[0];
        for (std::uint32_t component = 1; component < 4u; ++component) value = Select(state, u32, equal(state, selected[output], constant(component)), values[component], value);
        value = Select(state, u32, equal(state, selectors[output], constant(1u)), one, value);
        outputs[output] = Select(state, u32, equal(state, selectors[output], constant(0u)), constant(0u), value);
    }
    return composite(state, components, outputs);
}

std::uint32_t formatSwitch(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data);
std::uint32_t formattedCall(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data);
std::uint32_t formattedGpuCall(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data);
std::uint32_t formattedGpuFunction(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t components, bool store);

void formattedLoadSelectorCheck(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components) {
    auto& state = context.state;
    auto invalid = ConstantBool(state, false);
    for (std::uint32_t component = 0; component < components; ++component) {
        const auto selector = field(state, resource.word3, component * 3u, 3u);
        const auto reserved = equal(state, selector, ConstantU32(state, 3u));
        invalid = Binary(state, spv::OpLogicalOr, TypeBool(state), invalid, GcnGuestShaders() ? Binary(state, spv::OpLogicalOr, TypeBool(state), equal(state, selector, ConstantU32(state, 2u)), reserved) : reserved);
    }
    if (!faultCheckCovered(state, faultCheckKey(context, instruction, 9u + components), context.Arg(instruction, instruction.ArgumentCount() - 1u))) faultIf(context, instruction, invalid, resource.base, 0u, BdaAbi::FaultReason::InvalidDescriptor);
}

std::uint32_t formattedDispatch(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    if (memory.typed) {
        const auto info = GetFormatInfo(DecodeTBufferFormat(memory.dataFormat, memory.numberFormat));
        if (info.type == SpirvFormatComponentType::Unknown) context.Fail(instruction, "typed buffer instruction has an invalid format");
        return formatted(context, instruction, resource, info, components, store, data);
    }
    if (!store && memory.gpuDescriptor) formattedLoadSelectorCheck(context, instruction, resource, components);
    const auto* word = instruction.Argument(0)->Resolve()->Argument(3)->Resolve();
    if (memory.gpuDescriptor && word->HasImmediate()) {
        const auto bits = (word->ImmediateU32() >> 12u) & 0x7fu;
        const auto format = static_cast<IrBufferFormat>(GcnGuestShaders() ? GcnBufferFormats()[bits] : bits);
        if (!GcnGuestShaders() && bits == 0u) return store || components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
        if (format == IrBufferFormat::Invalid) context.Fail(instruction, "formatted buffer instruction has an invalid constant format");
        return formatted(context, instruction, resource, GetFormatInfo(format), components, store, data);
    }
    if (!memory.gpuDescriptor) return formattedCall(context, instruction, resource, components, store, data);
    return formattedGpuCall(context, instruction, resource, components, store, data);
}

std::uint32_t formatSwitch(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto format = field(state, resource.word3, 12u, 7u);
    constexpr std::uint32_t count = static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float);
    if (!store) {
        const auto type = components == 1u ? TypeU32(state) : TypeU32Composite(state, components);
        const auto zero = components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
        const auto above = Binary(state, spv::OpUGreaterThan, TypeBool(state), format, ConstantU32(state, count));
        const auto unsupported = Binary(state, spv::OpLogicalOr, TypeBool(state), equal(state, format, ConstantU32(state, 0u)), above);
        const auto faults = GcnGuestShaders() ? unsupported : above;
        const auto result = EmitValueIfElse(state, unsupported, type, [&] {
            if (memory.gpuDescriptor) EmitIfCondition(state, faults, [&] { RecordBdaFault(state, resource.base, ConstantU32(state, 0u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::InvalidDescriptor); });
            return zero;
        }, [&] { return genericFormattedLoad(context, instruction, resource, components, format, count); });
        if (memory.gpuDescriptor) StopBdaInvocationIf(state, faults);
        return result;
    }
    if (memory.gpuDescriptor) {
        const auto above = Binary(state, spv::OpUGreaterThan, TypeBool(state), format, ConstantU32(state, count));
        const auto unsupported = Binary(state, spv::OpLogicalOr, TypeBool(state), equal(state, format, ConstantU32(state, 0u)), above);
        const auto faults = GcnGuestShaders() ? unsupported : above;
        const auto result = EmitValueIfElse(state, unsupported, TypeU32(state), [&] {
            EmitIfCondition(state, faults, [&] { RecordBdaFault(state, resource.base, ConstantU32(state, 0u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::InvalidDescriptor); });
            return ConstantU32(state, 0u);
        }, [&] { return genericFormattedStore(context, instruction, resource, components, format, count, data); });
        StopBdaInvocationIf(state, faults);
        return result;
    }
    const auto merge = state.module.AllocateId();
    const auto invalid = state.module.AllocateId();
    std::array<std::uint32_t, count> labels{};
    std::vector<std::uint32_t> branch{spv::OpSwitch, format, invalid};
    for (std::uint32_t index = 0; index < count; ++index) {
        labels[index] = state.module.AllocateId();
        branch.insert(branch.end(), {index + 1u, labels[index]});
    }
    const auto type = store || components == 1u ? TypeU32(state) : TypeU32Composite(state, components);
    const auto result = state.module.AllocateId();
    std::vector<std::uint32_t> phi{spv::OpPhi, type, result};
    state.module.AddFunction(spv::OpSelectionMerge, merge, spv::SelectionControlMaskNone);
    state.module.AddFunction(branch);
    for (std::uint32_t index = 0; index < count; ++index) {
        EmitLabel(state, labels[index]);
        const auto value = formatted(context, instruction, resource, GetFormatInfo(static_cast<IrBufferFormat>(index + 1u)), components, store, data);
        const auto exit = state.module.AllocateId();
        state.module.AddFunction(spv::OpBranch, exit);
        EmitLabel(state, exit);
        state.module.AddFunction(spv::OpBranch, merge);
        phi.insert(phi.end(), {value, exit});
    }
    EmitLabel(state, invalid);
    if (memory.gpuDescriptor) RecordBdaFault(state, resource.base, ConstantU32(state, 0u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::InvalidDescriptor);
    const auto zero = store || components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
    const auto invalidExit = state.module.AllocateId();
    state.module.AddFunction(spv::OpBranch, invalidExit);
    EmitLabel(state, invalidExit);
    state.module.AddFunction(spv::OpBranch, merge);
    phi.insert(phi.end(), {zero, invalidExit});
    EmitLabel(state, merge);
    state.module.AddFunction(phi);
    const auto unsupported = Binary(state, spv::OpLogicalOr, TypeBool(state), equal(state, format, ConstantU32(state, 0u)), Binary(state, spv::OpUGreaterThan, TypeBool(state), format, ConstantU32(state, count)));
    if (memory.gpuDescriptor) StopBdaInvocationIf(state, unsupported);
    return result;
}

constexpr std::uint32_t SharedFormattedResource = 0xffffffffu;

bool sharedFormattedHelper(const SpirvEmitterState& state, std::uint32_t resource) {
    if (computeStage(state) || !PipelineSpecialization::RuntimeGraphicsFields(false)) return false;
    if (!runtimeBufferStride(state, resource) || !runtimeBufferFormat(state, resource) || !runtimeBufferAlignment(state, resource)) return false;
    return std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityStorageBufferArrayDynamicIndexing)) != state.supportedCapabilities.end();
}

std::uint32_t formattedCall(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    const auto valueType = components == 1u ? u32 : TypeU32Composite(state, components);
    const auto resultType = store ? state.module.Type(spv::OpTypeVoid) : valueType;
    const auto element = ResourceForDescriptor(state, DescriptorBindingKind::Buffers, memory.resource);
    const bool shared = sharedFormattedHelper(state, memory.resource);
    const bool loadBarrier = !store && memory.coherent && CoherentLoadNeedsBarrier(state);
    const std::array<std::uint32_t, 8> key{shared ? SharedFormattedResource : memory.resource, components, store ? 1u : 0u, memory.d16 ? 1u : 0u, memory.coherent ? 1u : 0u, static_cast<std::uint32_t>(memory.kind), memory.idxen ? 1u : 0u, loadBarrier ? 1u : 0u};
    auto function = state.formattedBufferFunctions.find(key);
    if (function == state.formattedBufferFunctions.end()) {
        const auto id = state.module.AllocateId();
        std::vector<std::uint32_t> parameterTypes(9u, u32);
        if (store) parameterTypes.push_back(valueType);
        if (shared) parameterTypes.push_back(u32);
        std::vector<std::uint32_t> typeWords{resultType};
        typeWords.insert(typeWords.end(), parameterTypes.begin(), parameterTypes.end());
        const auto functionType = state.module.Type(spv::OpTypeFunction, std::span<const std::uint32_t>(typeWords));
        const auto label = state.currentLabel;
        const auto byteOffset = state.memoryByteOffsets.at(element);
        struct Restore {
            SpirvEmitterState& state;
            std::uint32_t element;
            std::uint32_t label;
            std::uint32_t byteOffset;
            std::uint32_t misalignment;
            ~Restore() {
                state.module.EndHelperFunction();
                state.memoryByteOffsets.at(element) = byteOffset;
                state.currentLabel = label;
                state.bufferMisalignmentOverride = misalignment;
                state.bufferElementOverride = 0u;
                state.bufferByteOffsetOverride = 0u;
            }
        };
        state.module.BeginHelperFunction();
        const Restore restore{state, element, label, byteOffset, state.bufferMisalignmentOverride};
        state.module.AddFunction(spv::OpFunction, resultType, id, spv::FunctionControlDontInlineMask, functionType);
        std::vector<std::uint32_t> parameters(parameterTypes.size());
        for (std::size_t index = 0; index < parameters.size(); ++index) {
            parameters[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionParameter, parameterTypes[index], parameters[index]);
        }
        EmitLabel(state, state.module.AllocateId());
        state.memoryByteOffsets.at(element) = parameters[4];
        if (shared) {
            state.module.EmitCapability(spv::CapabilityStorageBufferArrayDynamicIndexing);
            state.bufferElementOverride = parameters.back();
            state.bufferByteOffsetOverride = parameters[4];
        }
        const auto first = PipelineSpecialization::BufferBase + memory.resource * PipelineSpecialization::BufferWords;
        RuntimeDescriptor shared{};
        auto validParameter = nonzero(state, parameters[8]);
        if (runtimeBufferAlignment(state, memory.resource)) {
            validParameter = nonzero(state, EmitAndConstant(state, parameters[8], 1u));
            state.bufferMisalignmentOverride = Binary(state, spv::OpShiftRightLogical, u32, parameters[8], ConstantU32(state, 1u));
        }
        const auto word3 = runtimeBufferFormat(state, memory.resource) ? parameters[6] : state.module.SpecializationConstant(u32, first + 1u, 0u);
        if (state.registrationModules || runtimeBufferStride(state, memory.resource)) {
            shared = {ConstantU32(state, 0u), parameters[3], parameters[5], word3, nonzero(state, parameters[7]), parameters[0], validParameter, parameters[1], parameters[2]};
        } else {
            const auto word1 = state.module.SpecializationConstant(u32, first, 0u);
            const auto stride = field(state, word1, 16u, 14u);
            const auto swizzle = both(state, both(state, nonzero(state, stride), nonzero(state, field(state, word1, 31u, 1u))), nonzero(state, parameters[7]));
            shared = {ConstantU32(state, 0u), parameters[3], stride, word3, swizzle, parameters[0], validParameter, parameters[1], parameters[2]};
        }
        const auto value = formatSwitch(context, instruction, shared, components, store, store ? parameters[9] : 0u);
        if (store) state.module.AddFunction(spv::OpReturn);
        else state.module.AddFunction(spv::OpReturnValue, value);
        state.module.AddFunction(spv::OpFunctionEnd);
        function = state.formattedBufferFunctions.emplace(key, id).first;
    }
    const auto offset = Binary(state, spv::OpIAdd, u32, context.Arg(instruction, 2u), ConstantU32(state, memory.offset));
    const auto result = state.module.AllocateId();
    const auto flag = [&](std::uint32_t condition) { return Select(state, u32, condition, ConstantU32(state, 1u), ConstantU32(state, 0u)); };
    const auto swizzle = flag(resource.swizzle);
    auto valid = flag(resource.valid);
    if (runtimeBufferAlignment(state, memory.resource) && memory.kind != ResourceKind::ScalarBuffer) valid = EmitOrU32(state, valid, Binary(state, spv::OpShiftLeftLogical, u32, descriptorMisalignment(context, instruction), ConstantU32(state, 1u)));
    std::vector<std::uint32_t> call{spv::OpFunctionCall, resultType, result, function->second, resource.index, offset, context.Arg(instruction, 3u), resource.records, state.memoryByteOffsets.at(element), resource.stride, resource.word3, swizzle, valid};
    if (store) call.push_back(data);
    if (shared) call.push_back(ConstantU32(state, element));
    state.module.AddFunction(call);
    return store ? ConstantU32(state, 0u) : result;
}

std::uint32_t reservedOwnChannel(SpirvEmitterState& state, std::uint32_t word3, std::uint32_t components) {
    constexpr auto formats = static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const auto format = field(state, word3, 12u, 7u);
    const auto known = Select(state, u32, Binary(state, spv::OpULessThanEqual, boolean, format, ConstantU32(state, formats)), format, ConstantU32(state, 0u));
    const auto componentCount = field(state, formatWords(state, known, formats, 1u)[0], 0u, 3u);
    auto reserved = ConstantBool(state, false);
    for (std::uint32_t output = 1u; output < components; ++output) {
        const auto own = equal(state, field(state, word3, output * 3u, 3u), ConstantU32(state, 2u));
        reserved = Binary(state, spv::OpLogicalOr, boolean, reserved, both(state, own, Binary(state, spv::OpUGreaterThanEqual, boolean, ConstantU32(state, output), componentCount)));
    }
    return both(state, nonzero(state, known), reserved);
}

std::uint32_t formattedGpuFunction(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t components, bool store) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const bool masksWrites = state.bdaFaultMasksWrites;
    const bool reportsFault = state.bdaStopsInvocations || masksWrites;
    const auto valueType = components == 1u ? u32 : TypeU32Composite(state, components);
    const auto resultType = reportsFault ? (store ? u32 : state.module.Type(spv::OpTypeStruct, valueType, u32)) : (store ? state.module.Type(spv::OpTypeVoid) : valueType);
    const bool loadBarrier = !store && memory.coherent && CoherentLoadNeedsBarrier(state);
    const std::array<std::uint32_t, 8> key{components, store ? 1u : 0u, memory.d16 ? 1u : 0u, memory.coherent ? 1u : 0u, static_cast<std::uint32_t>(memory.kind), masksWrites ? 2u : reportsFault ? 1u : 0u, memory.idxen ? 1u : 0u, loadBarrier ? 1u : 0u};
    auto function = state.formattedGpuBufferFunctions.find(key);
    if (function == state.formattedGpuBufferFunctions.end()) {
        const auto id = state.module.AllocateId();
        const auto functionType = store ? state.module.Type(spv::OpTypeFunction, resultType, u64, u32, u32, u32, boolean, u32, boolean, u32, u32, u32, valueType)
                                        : state.module.Type(spv::OpTypeFunction, resultType, u64, u32, u32, u32, boolean, u32, boolean, u32, u32, u32);
        struct Restore {
            SpirvEmitterState& state;
            std::uint32_t label;
            std::uint32_t stopValue;
            bool stops;
            bool masksWrites;
            ~Restore() {
                state.module.EndHelperFunction();
                state.currentLabel = label;
                state.bdaStopValue = stopValue;
                state.bdaStopsInvocations = stops;
                state.bdaFaultMasksWrites = masksWrites;
                state.bdaPcOverride = 0u;
            }
        };
        state.module.BeginHelperFunction();
        const Restore restore{state, state.currentLabel, state.bdaStopValue, state.bdaStopsInvocations, state.bdaFaultMasksWrites};
        state.bdaStopsInvocations = reportsFault;
        state.bdaFaultMasksWrites = false;
        state.module.AddName(id, std::string(store ? "store" : "load") + "_formatted_gpu_buffer_x" + std::to_string(components));
        state.module.AddFunction(spv::OpFunction, resultType, id, spv::FunctionControlDontInlineMask, functionType);
        const std::array<std::uint32_t, 11> types{u64, u32, u32, u32, boolean, u32, boolean, u32, u32, u32, valueType};
        std::array<std::uint32_t, 11> parameters{};
        for (std::uint32_t index = 0; index < (store ? 11u : 10u); ++index) {
            parameters[index] = state.module.AllocateId();
            state.module.AddFunction(spv::OpFunctionParameter, types[index], parameters[index]);
        }
        EmitLabel(state, state.module.AllocateId());
        const auto zero = components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
        state.bdaStopValue = reportsFault ? (store ? ConstantU32(state, 1u) : state.module.Constant(spv::OpConstantComposite, resultType, zero, ConstantU32(state, 1u))) : 0u;
        state.bdaPcOverride = parameters[9];
        const RuntimeDescriptor shared{parameters[0], parameters[1], parameters[2], parameters[3], parameters[4], parameters[5], parameters[6], parameters[7], parameters[8]};
        auto faulted = ConstantU32(state, 0u);
        if (!store && components > 1u && !GcnGuestShaders()) {
            const auto reserved = reservedOwnChannel(state, shared.word3, components);
            EmitIfCondition(state, reserved, [&] { RecordBdaFault(state, shared.base, ConstantU32(state, 0u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::InvalidDescriptor); });
            if (masksWrites) faulted = Select(state, u32, reserved, ConstantU32(state, 1u), ConstantU32(state, 0u));
            else StopBdaInvocationIf(state, reserved);
        }
        const auto value = formatSwitch(context, instruction, shared, components, store, store ? parameters[10] : 0u);
        if (!reportsFault && store) {
            state.module.AddFunction(spv::OpReturn);
        } else {
            auto returned = reportsFault && store ? ConstantU32(state, 0u) : value;
            if (reportsFault && !store) {
                returned = state.module.AllocateId();
                state.module.AddFunction(spv::OpCompositeConstruct, resultType, returned, value, faulted);
            }
            state.module.AddFunction(spv::OpReturnValue, returned);
        }
        state.module.AddFunction(spv::OpFunctionEnd);
        function = state.formattedGpuBufferFunctions.emplace(key, id).first;
    }
    return function->second;
}

std::uint32_t formattedGpuCall(SpirvValueEmitContext& context, const IrValue& instruction, const RuntimeDescriptor& resource, std::uint32_t components, bool store, std::uint32_t data) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto u32 = TypeU32(state);
    const auto boolean = TypeBool(state);
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto valueType = components == 1u ? u32 : TypeU32Composite(state, components);
    const auto resultType = reportsFault ? (store ? u32 : state.module.Type(spv::OpTypeStruct, valueType, u32)) : (store ? state.module.Type(spv::OpTypeVoid) : valueType);
    const auto functionId = formattedGpuFunction(context, instruction, components, store);
    const auto offset = Binary(state, spv::OpIAdd, u32, context.Arg(instruction, 2u), ConstantU32(state, memory.offset));
    std::vector<std::uint32_t> call{spv::OpFunctionCall, resultType, state.module.AllocateId(), functionId, resource.base, resource.records, resource.stride, resource.word3, resource.swizzle, resource.index, resource.valid, offset, context.Arg(instruction, 3u), BdaInstructionPc(state, instruction)};
    if (store) call.push_back(data);
    state.module.AddFunction(call);
    const auto result = call[2];
    if (!reportsFault) return store ? ConstantU32(state, 0u) : result;
    if (store) {
        StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, boolean, result, ConstantU32(state, 0u)));
        return ConstantU32(state, 0u);
    }
    const auto stopped = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, result, 1u);
    StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, boolean, stopped, ConstantU32(state, 0u)));
    const auto value = state.module.AllocateId();
    state.module.AddFunction(spv::OpCompositeExtract, valueType, value, result, 0u);
    return value;
}

bool formattedLoopGroupable(SpirvValueEmitContext& context, const IrValue& instruction) {
    const auto& memory = context.Memory(instruction);
    if (!memory.formatted || memory.typed || !memory.gpuDescriptor) return false;
    const auto* handle = instruction.Argument(0)->Resolve();
    if (handle->Opcode() != IrOpcode::GetBufferResource || handle->ArgumentCount() != 4u) return false;
    return !handle->Argument(3)->Resolve()->HasImmediate();
}

bool writesMemoryOpcode(IrOpcode opcode) {
    const auto buffer = BufferAccessOf(opcode);
    const auto shared = SharedAccessOf(opcode);
    const auto address = AddressOpcodeInfoOf(opcode).access;
    const auto image = ImageOpcodeInfoOf(opcode).access;
    return buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || (shared != SharedAccess::None && shared != SharedAccess::Read) || address == AddressAccess::Write || address == AddressAccess::Atomic ||
        image == ImageAccess::Write || image == ImageAccess::Atomic || opcode == IrOpcode::Barrier || opcode == IrOpcode::StoreVectorWindow || opcode == IrOpcode::StoreSplitState;
}

std::vector<const IrValue*> formattedLoopMembers(SpirvValueEmitContext& context, const IrValue& instruction, bool (*groupable)(SpirvValueEmitContext&, const IrValue&) = formattedLoopGroupable) {
    auto& state = context.state;
    std::vector<const IrValue*> members{&instruction};
    const IrBlock* block = instruction.Parent();
    if (block == nullptr || state.laneCount != 1u) return members;
    const auto& instructions = block->Instructions();
    std::unordered_map<const IrValue*, std::size_t> position;
    std::size_t at = 0;
    for (const IrValue* value : instructions) position[value] = at++;
    const auto head = position.find(&instruction);
    if (head == position.end()) return members;
    const auto available = [&](const IrValue* value) {
        if (value == nullptr) return false;
        value = value->Resolve();
        if (value->HasImmediate() || value->Parent() != block) return true;
        const auto found = position.find(value);
        return found != position.end() && found->second < head->second;
    };
    const auto& memory = context.Memory(instruction);
    auto next = std::find(instructions.begin(), instructions.end(), &instruction);
    for (++next; next != instructions.end() && members.size() < 8u; ++next) {
        const IrValue* other = *next;
        if (writesMemoryOpcode(other->Opcode())) break;
        if (other->Opcode() != instruction.Opcode() || state.formattedLoopLoads.contains(other) || !groupable(context, *other)) continue;
        const auto& otherMemory = context.Memory(*other);
        if (otherMemory.d16 != memory.d16 || otherMemory.coherent != memory.coherent || otherMemory.kind != memory.kind || otherMemory.idxen != memory.idxen) continue;
        bool ready = true;
        for (std::size_t index = 1; index < other->ArgumentCount() && ready; ++index) ready = index == 4u || available(other->Argument(index));
        const auto* handle = other->Argument(0)->Resolve();
        for (std::size_t index = 0; index < handle->ArgumentCount() && ready; ++index) ready = available(handle->Argument(index));
        if (ready) members.push_back(other);
    }
    return members;
}

std::uint32_t formattedLoopGroup(SpirvValueEmitContext& context, const std::vector<const IrValue*>& members, std::uint32_t components) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const bool reportsFault = state.bdaStopsInvocations || state.bdaFaultMasksWrites;
    const auto valueType = components == 1u ? u32 : TypeU32Composite(state, components);
    const auto resultType = reportsFault ? state.module.Type(spv::OpTypeStruct, valueType, u32) : valueType;
    const auto zero = components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
    const auto function = formattedGpuFunction(context, *members.front(), components, false);
    const std::array<std::uint32_t, 11> fieldTypes{u64, u32, u32, u32, boolean, u32, boolean, u32, u32, u32, boolean};
    const auto packType = state.module.Type(spv::OpTypeStruct, fieldTypes[0], fieldTypes[1], fieldTypes[2], fieldTypes[3], fieldTypes[4], fieldTypes[5], fieldTypes[6], fieldTypes[7], fieldTypes[8], fieldTypes[9], fieldTypes[10]);
    const auto noPack = state.module.Constant(spv::OpConstantNull, packType);
    const auto count = static_cast<std::uint32_t>(members.size());
    const auto selectValue = [&](std::uint32_t condition, std::uint32_t whenTrue, std::uint32_t whenFalse) {
        if (components == 1u) return Select(state, u32, condition, whenTrue, whenFalse);
        std::array<std::uint32_t, 4> parts{};
        for (std::uint32_t component = 0; component < components; ++component) {
            const auto left = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, left, whenTrue, component);
            const auto right = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, u32, right, whenFalse, component);
            parts[component] = Select(state, u32, condition, left, right);
        }
        return composite(state, components, parts);
    };
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto index = state.module.AllocateId();
    const auto nextIndex = state.module.AllocateId();
    std::vector<std::uint32_t> gathered(count), nextGathered(count);
    for (std::uint32_t item = 0; item < count; ++item) {
        gathered[item] = state.module.AllocateId();
        nextGathered[item] = state.module.AllocateId();
    }
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, index, ConstantU32(state, 0u), entry, nextIndex, continuation);
    for (std::uint32_t item = 0; item < count; ++item) state.module.AddFunction(spv::OpPhi, valueType, gathered[item], zero, entry, nextGathered[item], continuation);
    const auto more = Binary(state, spv::OpULessThan, boolean, index, ConstantU32(state, count));
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
    EmitLabel(state, body);
    std::vector<std::uint32_t> isItem(count), packs(count);
    for (std::uint32_t item = 0; item < count; ++item) {
        const auto& member = *members[item];
        isItem[item] = equal(state, index, ConstantU32(state, item));
        packs[item] = EmitValueOrDefaultIfCondition(state, isItem[item], packType, noPack, [&] {
            const auto active = context.Arg(member, member.ArgumentCount() - 1u);
            return EmitValueOrDefaultIfCondition(state, active, packType, noPack, [&] {
                const auto resource = descriptor(context, member, active, keepsType2Destination(member, context.Memory(member)));
                EmitIfCondition(state, resource.valid, [&] { formattedLoadSelectorCheck(context, member, resource, components); });
                const auto offset = Binary(state, spv::OpIAdd, u32, context.Arg(member, 2u), ConstantU32(state, context.Memory(member).offset));
                const auto pack = state.module.AllocateId();
                std::vector<std::uint32_t> words{spv::OpCompositeConstruct, packType, pack, resource.base, resource.records, resource.stride, resource.word3, resource.swizzle, resource.index, resource.valid, offset, context.Arg(member, 3u), BdaInstructionPc(state, member), resource.valid};
                state.module.AddFunction(std::span<const std::uint32_t>(words));
                return pack;
            });
        });
    }
    std::array<std::uint32_t, 11> arguments{};
    for (std::uint32_t field = 0; field < 11u; ++field) {
        std::vector<std::uint32_t> values(count);
        for (std::uint32_t item = 0; item < count; ++item) {
            values[item] = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, fieldTypes[field], values[item], packs[item], field);
        }
        auto picked = values[count - 1u];
        for (std::uint32_t item = count - 1u; item-- > 0u;) picked = Select(state, fieldTypes[field], isItem[item], values[item], picked);
        arguments[field] = picked;
    }
    const auto value = EmitValueOrDefaultIfCondition(state, arguments[10], valueType, zero, [&] {
        const auto result = state.module.AllocateId();
        std::vector<std::uint32_t> call{spv::OpFunctionCall, resultType, result, function};
        call.insert(call.end(), arguments.begin(), arguments.begin() + 10);
        state.module.AddFunction(std::span<const std::uint32_t>(call));
        if (!reportsFault) return result;
        const auto stopped = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, stopped, result, 1u);
        StopBdaInvocationIf(state, Binary(state, spv::OpINotEqual, boolean, stopped, ConstantU32(state, 0u)));
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, valueType, loaded, result, 0u);
        return loaded;
    });
    for (std::uint32_t item = 0; item < count; ++item) state.module.AddFunction(spv::OpCopyObject, valueType, nextGathered[item], selectValue(isItem[item], value, gathered[item]));
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, nextIndex, index, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    for (std::uint32_t item = 1; item < count; ++item) state.formattedLoopLoads[members[item]] = gathered[item];
    return gathered[0];
}

std::uint32_t groupedLoadValue(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t value, std::uint32_t components) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    if (!keepsType2Destination(instruction, memory)) return value;
    const auto u32 = TypeU32(state);
    const auto* handle = instruction.Argument(0)->Resolve();
    const auto* cached = cachedFields(context, handle);
    const auto word3 = boundWord3(context, *handle, cached != nullptr && cached->word3 != 0u ? cached->word3 : context.Arg(*handle, 3u), memory.gpuDescriptor);
    const auto discarded = both(state, context.Arg(instruction, instruction.ArgumentCount() - 1u), equal(state, field(state, word3, 30u, 2u), ConstantU32(state, 2u)));
    const auto previous = context.Arg(instruction, 4u);
    if (components == 1u) return Select(state, u32, discarded, previous, value);
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t component = 0; component < components; ++component) {
        const auto kept = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, kept, previous, component);
        const auto loaded = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, loaded, value, component);
        values[component] = Select(state, u32, discarded, kept, loaded);
    }
    return composite(state, components, values);
}

bool bufferLoopGroupable(SpirvValueEmitContext& context, const IrValue& instruction) {
    const auto& memory = context.Memory(instruction);
    const auto opcode = instruction.Opcode();
    if (opcode != IrOpcode::LoadBufferU32 && opcode != IrOpcode::LoadBufferU32x2 && opcode != IrOpcode::LoadBufferU32x3 && opcode != IrOpcode::LoadBufferU32x4) return false;
    if (memory.formatted || !memory.gpuDescriptor || memory.dataBits != 32u || BdaByteReadsForced() || context.state.bdaProbeFunction == 0) return false;
    if (opcode == IrOpcode::LoadBufferU32 && memory.coherent) return false;
    const auto* handle = instruction.Argument(0)->Resolve();
    return handle->Opcode() == IrOpcode::GetBufferResource && handle->ArgumentCount() == 4u;
}

std::uint32_t bufferLoopGroup(SpirvValueEmitContext& context, const std::vector<const IrValue*>& members, std::uint32_t components) {
    auto& state = context.state;
    const auto u32 = TypeU32(state);
    const auto u64 = TypeScalarU64(state);
    const auto boolean = TypeBool(state);
    const auto vector = TypeU32Vector(state, 4);
    const auto count = static_cast<std::uint32_t>(members.size());
    std::vector<std::uint32_t> fieldTypes{boolean};
    for (std::uint32_t component = 0; component < components; ++component) fieldTypes.push_back(u64);
    for (std::uint32_t component = 0; component < components; ++component) fieldTypes.push_back(boolean);
    const auto packType = [&] {
        switch (components) {
            case 1u: return state.module.Type(spv::OpTypeStruct, fieldTypes[0], fieldTypes[1], fieldTypes[2]);
            case 2u: return state.module.Type(spv::OpTypeStruct, fieldTypes[0], fieldTypes[1], fieldTypes[2], fieldTypes[3], fieldTypes[4]);
            case 3u: return state.module.Type(spv::OpTypeStruct, fieldTypes[0], fieldTypes[1], fieldTypes[2], fieldTypes[3], fieldTypes[4], fieldTypes[5], fieldTypes[6]);
            default: return state.module.Type(spv::OpTypeStruct, fieldTypes[0], fieldTypes[1], fieldTypes[2], fieldTypes[3], fieldTypes[4], fieldTypes[5], fieldTypes[6], fieldTypes[7], fieldTypes[8]);
        }
    }();
    const auto noPack = state.module.Constant(spv::OpConstantNull, packType);
    struct Prepared {
        std::uint32_t contiguous;
        std::array<std::uint32_t, 4> guest{};
        std::array<std::uint32_t, 4> inBounds{};
    };
    std::vector<Prepared> prepared(count);
    for (std::uint32_t item = 0; item < count; ++item) {
        const auto& member = *members[item];
        const auto active = context.Arg(member, member.ArgumentCount() - 1u);
        const auto pack = EmitValueOrDefaultIfCondition(state, active, packType, noPack, [&] {
            const auto resource = descriptor(context, member, active, keepsType2Destination(member, context.Memory(member)));
            const auto spanAddresses = dwordAddresses(context, member, resource, components, 4u);
            auto contiguous = spanAddresses[0].inBounds;
            for (std::uint32_t component = 1; component < components; ++component) {
                const auto next = Binary(state, spv::OpIAdd, u64, spanAddresses[0].guest, BdaConstant(state, component * 4u));
                contiguous = both(state, contiguous, both(state, spanAddresses[component].inBounds, equal(state, spanAddresses[component].guest, next)));
            }
            std::vector<std::uint32_t> words{spv::OpCompositeConstruct, packType, state.module.AllocateId(), contiguous};
            for (std::uint32_t component = 0; component < components; ++component) words.push_back(spanAddresses[component].guest);
            for (std::uint32_t component = 0; component < components; ++component) words.push_back(spanAddresses[component].inBounds);
            state.module.AddFunction(std::span<const std::uint32_t>(words));
            return words[2];
        });
        const auto extract = [&](std::uint32_t type, std::uint32_t field) {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, type, value, pack, field);
            return value;
        };
        prepared[item].contiguous = extract(boolean, 0u);
        for (std::uint32_t component = 0; component < components; ++component) {
            prepared[item].guest[component] = extract(u64, 1u + component);
            prepared[item].inBounds[component] = extract(boolean, 1u + components + component);
        }
    }
    const auto zero = ConstantU32(state, 0u);
    const auto entry = state.currentLabel;
    const auto header = state.module.AllocateId();
    const auto body = state.module.AllocateId();
    const auto continuation = state.module.AllocateId();
    const auto merge = state.module.AllocateId();
    const auto index = state.module.AllocateId();
    const auto nextIndex = state.module.AllocateId();
    const auto slots = count * components;
    std::vector<std::uint32_t> gathered(slots), nextGathered(slots);
    for (std::uint32_t slot = 0; slot < slots; ++slot) {
        gathered[slot] = state.module.AllocateId();
        nextGathered[slot] = state.module.AllocateId();
    }
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, header);
    state.module.AddFunction(spv::OpPhi, u32, index, zero, entry, nextIndex, continuation);
    for (std::uint32_t slot = 0; slot < slots; ++slot) state.module.AddFunction(spv::OpPhi, u32, gathered[slot], zero, entry, nextGathered[slot], continuation);
    const auto more = Binary(state, spv::OpULessThan, boolean, index, ConstantU32(state, slots));
    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
    EmitLabel(state, body);
    const auto itemIndex = Binary(state, spv::OpUDiv, u32, index, ConstantU32(state, components));
    const auto componentIndex = Binary(state, spv::OpUMod, u32, index, ConstantU32(state, components));
    std::vector<std::uint32_t> isItem(count);
    std::array<std::uint32_t, 4> isComponent{};
    for (std::uint32_t item = 0; item < count; ++item) isItem[item] = equal(state, itemIndex, ConstantU32(state, item));
    for (std::uint32_t component = 0; component < components; ++component) isComponent[component] = equal(state, componentIndex, ConstantU32(state, component));
    const auto pick = [&](std::uint32_t type, auto&& valueOf) {
        auto value = valueOf(count - 1u);
        for (std::uint32_t item = count - 1u; item-- > 0u;) value = Select(state, type, isItem[item], valueOf(item), value);
        return value;
    };
    const auto contiguous = pick(boolean, [&](std::uint32_t item) { return prepared[item].contiguous; });
    auto guest = pick(u64, [&](std::uint32_t item) {
        auto value = prepared[item].guest[components - 1u];
        for (std::uint32_t component = components - 1u; component-- > 0u;) value = Select(state, u64, isComponent[component], prepared[item].guest[component], value);
        return value;
    });
    auto inBounds = pick(boolean, [&](std::uint32_t item) {
        auto value = prepared[item].inBounds[components - 1u];
        for (std::uint32_t component = components - 1u; component-- > 0u;) value = Select(state, boolean, isComponent[component], prepared[item].inBounds[component], value);
        return value;
    });
    const auto first = pick(u64, [&](std::uint32_t item) { return prepared[item].guest[0]; });
    guest = Select(state, u64, contiguous, first, guest);
    inBounds = Select(state, boolean, contiguous, isComponent[0], inBounds);
    const auto used = Select(state, u32, contiguous, ConstantU32(state, (1u << components) - 1u), ConstantU32(state, 1u));
    const auto pc = pick(u32, [&](std::uint32_t item) { return BdaInstructionPc(state, *members[item]); });
    const auto read = EmitValueOrDefaultIfCondition(state, inBounds, vector, ConstantU32CompositeZero(state, 4u), [&] {
        const auto savedPc = std::exchange(state.bdaPcOverride, pc);
        const auto values = EmitBdaSpanRead(context, *members.front(), guest, used);
        state.bdaPcOverride = savedPc;
        const auto quad = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeConstruct, vector, quad, values[0], values[1], values[2], values[3]);
        return quad;
    });
    std::array<std::uint32_t, 4> values{};
    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
        values[dword] = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, u32, values[dword], read, dword);
    }
    for (std::uint32_t item = 0; item < count; ++item) {
        for (std::uint32_t component = 0; component < components; ++component) {
            const auto slot = item * components + component;
            const auto fromContiguous = Select(state, u32, isComponent[0], values[component], gathered[slot]);
            const auto fromSingle = Select(state, u32, isComponent[component], values[0], gathered[slot]);
            const auto updated = Select(state, u32, contiguous, fromContiguous, fromSingle);
            state.module.AddFunction(spv::OpCopyObject, u32, nextGathered[slot], Select(state, u32, isItem[item], updated, gathered[slot]));
        }
    }
    state.module.AddFunction(spv::OpBranch, continuation);
    EmitLabel(state, continuation);
    state.module.AddFunction(spv::OpIAdd, u32, nextIndex, index, ConstantU32(state, 1u));
    state.module.AddFunction(spv::OpBranch, header);
    EmitLabel(state, merge);
    std::uint32_t headValue = 0;
    for (std::uint32_t item = 0; item < count; ++item) {
        std::array<std::uint32_t, 4> parts{};
        for (std::uint32_t component = 0; component < components; ++component) parts[component] = gathered[item * components + component];
        const auto value = composite(state, components, parts);
        if (item == 0u) headValue = value;
        else state.formattedLoopLoads[members[item]] = value;
    }
    return headValue;
}

struct CoherentPair {
    MemoryResourceAccess wide;
    std::uint32_t index;
    std::uint32_t usable;
};

std::optional<CoherentPair> coherentPair(SpirvValueEmitContext& context, const IrValue& instruction, const std::array<RuntimeAddress, 4>& addresses, std::uint32_t components) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    if (components != 2u || !memory.coherent || memory.gpuDescriptor || memory.dataBits != 32u || state.storageBufferU64Variable == 0u) return std::nullopt;
    const auto& low = addresses[0];
    const auto& high = addresses[1];
    const auto wide = directAccess(context, instruction, true);
    const auto byte = EmitAddU32(state, low.guest, wide.byteOffset);
    const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byte, ConstantU32(state, 3u));
    const auto aligned = both(state, equal(state, baseMisalignment(context, instruction), ConstantU32(state, 0u)), equal(state, EmitAndConstant(state, byte, 7u), ConstantU32(state, 0u)));
    const auto adjacent = equal(state, high.guest, EmitAddU32(state, low.guest, ConstantU32(state, 4u)));
    const auto inBounds = both(state, both(state, both(state, low.inBounds, high.inBounds), withoutWrap(state, low.guest, byte)), EmitMemoryElementInBounds(state, wide, index));
    return CoherentPair{wide, index, both(state, both(state, aligned, adjacent), inBounds)};
}

}

void PrepareRuntimeBufferFields(SpirvValueEmitContext& context, const IrValue& handle) {
    PrepareFields(context, handle);
}

void PlanFaultCheckDominators(SpirvEmitterState& state, const IrProgram& program) {
    state.faultChecks.clear();
    state.checkedSrtGuards.clear();
    state.faultDominators.clear();
    state.faultCheckDedup = std::getenv("APS5_NO_FAULT_CHECK_DEDUP") == nullptr;
    if (!state.faultCheckDedup) return;
    const auto& order = program.BlockOrder();
    if (order.empty() || !order.front()->Predecessors().empty()) return;
    std::vector<const IrBlock*> postorder;
    std::unordered_map<const IrBlock*, std::uint32_t> number;
    std::vector<std::pair<const IrBlock*, std::size_t>> stack{{order.front(), 0u}};
    std::unordered_map<const IrBlock*, bool> seen{{order.front(), true}};
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = block->Successors();
        if (next < successors.size()) {
            const IrBlock* successor = successors[next++];
            if (!seen[successor]) {
                seen[successor] = true;
                stack.push_back({successor, 0u});
            }
            continue;
        }
        number[block] = static_cast<std::uint32_t>(postorder.size());
        postorder.push_back(block);
        stack.pop_back();
    }
    auto& idom = state.faultDominators;
    idom[order.front()] = order.front();
    const auto intersect = [&](const IrBlock* left, const IrBlock* right) {
        while (left != right) {
            while (number.at(left) < number.at(right)) left = idom.at(left);
            while (number.at(right) < number.at(left)) right = idom.at(right);
        }
        return left;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto at = postorder.rbegin(); at != postorder.rend(); ++at) {
            const IrBlock* block = *at;
            if (block == order.front()) continue;
            const IrBlock* chosen = nullptr;
            for (const IrBlock* predecessor : block->Predecessors()) {
                if (!idom.contains(predecessor)) continue;
                chosen = chosen == nullptr ? predecessor : intersect(predecessor, chosen);
            }
            if (chosen != nullptr && (!idom.contains(block) || idom.at(block) != chosen)) {
                idom[block] = chosen;
                changed = true;
            }
        }
    }
}

std::uint32_t EmitRuntimeBufferLoad(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t components) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    if (const auto grouped = state.formattedLoopLoads.find(&instruction); grouped != state.formattedLoopLoads.end()) return groupedLoadValue(context, instruction, grouped->second, components);
    if (state.sharesReadSites && formattedLoopGroupable(context, instruction)) {
        const auto members = formattedLoopMembers(context, instruction);
        if (members.size() >= 2u) return groupedLoadValue(context, instruction, formattedLoopGroup(context, members, components), components);
    }
    if (state.sharesReadSites && bufferLoopGroupable(context, instruction)) {
        const auto members = formattedLoopMembers(context, instruction, bufferLoopGroupable);
        if (members.size() >= 2u) return groupedLoadValue(context, instruction, bufferLoopGroup(context, members, components), components);
    }
    const auto type = components == 1u ? TypeU32(state) : TypeU32Composite(state, components);
    const auto zero = components == 1u ? ConstantU32(state, 0u) : ConstantU32CompositeZero(state, components);
    const bool preserveType2 = keepsType2Destination(instruction, memory);
    const std::uint32_t previous = preserveType2 ? context.Arg(instruction, 4u) : 0u;
    return EmitValueOrDefaultIfCondition(state, context.Arg(instruction, instruction.ArgumentCount() - 1u), type, zero, [&] {
        const auto resource = descriptor(context, instruction, context.Arg(instruction, instruction.ArgumentCount() - 1u), preserveType2);
        const auto read = [&]() -> std::uint32_t {
            if (memory.formatted) return EmitValueOrDefaultIfCondition(state, resource.valid, type, zero, [&] { return formattedDispatch(context, instruction, resource, components, false, 0u); });
            const bool spanRead = memory.gpuDescriptor && memory.dataBits == 32u && components > 1u && !BdaByteReadsForced();
            const auto addresses = dwordAddresses(context, instruction, resource, components, memory.dataBits / 8u);
            const auto readComponents = [&] {
                std::array<std::uint32_t, 4> values{};
                for (std::uint32_t component = 0; component < components; ++component) {
                    const auto& access = addresses[component];
                    values[component] = memory.gpuDescriptor ? (memory.dataBits == 32u ? EmitBdaGuardedDwordRead(context, instruction, access.guest, access.inBounds) : EmitValueOrZeroIfCondition(state, access.inBounds, [&] { return readBuffer(context, instruction, access.guest, memory.dataBits); }))
                                                             : memory.dataBits == 16u ? readBufferHalf(context, instruction, access.guest, access.inBounds)
                                                                                      : readBuffer(context, instruction, access.guest, memory.dataBits, access.inBounds);
                }
                return composite(state, components, values);
            };
            if (spanRead) {
                auto contiguous = addresses[0].inBounds;
                for (std::uint32_t component = 1; component < components; ++component) {
                    const auto next = Binary(state, spv::OpIAdd, TypeScalarU64(state), addresses[0].guest, BdaConstant(state, component * 4u));
                    contiguous = both(state, contiguous, both(state, addresses[component].inBounds, equal(state, addresses[component].guest, next)));
                }
                if (state.sharesReadSites && state.bdaProbeFunction != 0) {
                    const auto u32 = TypeU32(state);
                    const auto u64 = TypeScalarU64(state);
                    const auto boolean = TypeBool(state);
                    const auto vector = TypeU32Vector(state, 4);
                    const auto zero = ConstantU32(state, 0u);
                    const auto entry = state.currentLabel;
                    const auto header = state.module.AllocateId();
                    const auto body = state.module.AllocateId();
                    const auto continuation = state.module.AllocateId();
                    const auto merge = state.module.AllocateId();
                    const auto index = state.module.AllocateId();
                    const auto nextIndex = state.module.AllocateId();
                    std::array<std::uint32_t, 4> gathered{};
                    std::array<std::uint32_t, 4> nextGathered{};
                    for (std::uint32_t component = 0; component < components; ++component) {
                        gathered[component] = state.module.AllocateId();
                        nextGathered[component] = state.module.AllocateId();
                    }
                    const auto passes = Select(state, u32, contiguous, ConstantU32(state, 1u), ConstantU32(state, components));
                    state.module.AddFunction(spv::OpBranch, header);
                    EmitLabel(state, header);
                    state.module.AddFunction(spv::OpPhi, u32, index, zero, entry, nextIndex, continuation);
                    for (std::uint32_t component = 0; component < components; ++component) state.module.AddFunction(spv::OpPhi, u32, gathered[component], zero, entry, nextGathered[component], continuation);
                    const auto more = Binary(state, spv::OpULessThan, boolean, index, passes);
                    state.module.AddFunction(spv::OpLoopMerge, merge, continuation, spv::LoopControlDontUnrollMask);
                    state.module.AddFunction(spv::OpBranchConditional, more, body, merge);
                    EmitLabel(state, body);
                    std::array<std::uint32_t, 4> isComponent{};
                    for (std::uint32_t component = 0; component < components; ++component) isComponent[component] = equal(state, index, ConstantU32(state, component));
                    auto guest = addresses[components - 1u].guest;
                    auto inBounds = addresses[components - 1u].inBounds;
                    for (std::uint32_t component = components - 1u; component-- > 0u;) {
                        guest = Select(state, u64, isComponent[component], addresses[component].guest, guest);
                        inBounds = Select(state, boolean, isComponent[component], addresses[component].inBounds, inBounds);
                    }
                    guest = Select(state, u64, contiguous, addresses[0].guest, guest);
                    inBounds = Select(state, boolean, contiguous, ConstantBool(state, true), inBounds);
                    const auto used = Select(state, u32, contiguous, ConstantU32(state, (1u << components) - 1u), ConstantU32(state, 1u));
                    const auto read = EmitValueOrDefaultIfCondition(state, inBounds, vector, ConstantU32CompositeZero(state, 4u), [&] {
                        const auto values = EmitBdaSpanRead(context, instruction, guest, used);
                        const auto quad = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeConstruct, vector, quad, values[0], values[1], values[2], values[3]);
                        return quad;
                    });
                    std::array<std::uint32_t, 4> values{};
                    for (std::uint32_t dword = 0; dword < 4u; ++dword) {
                        values[dword] = state.module.AllocateId();
                        state.module.AddFunction(spv::OpCompositeExtract, u32, values[dword], read, dword);
                    }
                    for (std::uint32_t component = 0; component < components; ++component) {
                        const auto single = Select(state, u32, isComponent[component], values[0], gathered[component]);
                        state.module.AddFunction(spv::OpCopyObject, u32, nextGathered[component], Select(state, u32, contiguous, values[component], single));
                    }
                    state.module.AddFunction(spv::OpBranch, continuation);
                    EmitLabel(state, continuation);
                    state.module.AddFunction(spv::OpIAdd, u32, nextIndex, index, ConstantU32(state, 1u));
                    state.module.AddFunction(spv::OpBranch, header);
                    EmitLabel(state, merge);
                    return composite(state, components, gathered);
                }
                return EmitValueIfElse(state, contiguous, type, [&] {
                    return composite(state, components, EmitBdaDwordReads(context, instruction, addresses[0].guest, 0u, components, true));
                }, readComponents);
            }
            const auto pair = coherentPair(context, instruction, addresses, components);
            if (!pair) return readComponents();
            return EmitValueIfElse(state, pair->usable, type, [&] {
                const auto pointer = EmitStorageBufferElementPointer(state, pair->wide, pair->index, TypeStorageBufferU64ElementPointer(state));
                const auto value = state.module.AllocateId();
                state.module.AddFunction(spv::OpAtomicLoad, TypeScalarU64(state), value, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone));
                const auto high = Binary(state, spv::OpShiftRightLogical, TypeScalarU64(state), value, BdaConstant(state, 32u));
                return composite(state, 2u, {Unary(state, spv::OpUConvert, TypeU32(state), value), Unary(state, spv::OpUConvert, TypeU32(state), high), 0u, 0u});
            }, readComponents);
        };
        if (!preserveType2) return read();
        const auto discarded = Binary(state, spv::OpIEqual, TypeBool(state), field(state, resource.word3, 30u, 2u), ConstantU32(state, 2u));
        return EmitValueIfElse(state, discarded, type, [&] { return previous; }, read);
    });
}

void EmitRuntimeBufferStore(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t components) {
    auto& state = context.state;
    const auto& memory = context.Memory(instruction);
    const auto active = context.Arg(instruction, instruction.ArgumentCount() - 1u);
    const bool pairable = components == 2u && memory.coherent && state.storageBufferU64Variable != 0u;
    if (!memory.gpuDescriptor && !memory.formatted && memory.dataBits == 32u && !pairable) {
        const auto resource = descriptor(context, instruction, active);
        const auto values = storeValues(state, storeData(context, instruction), components);
        const auto addresses = dwordAddresses(context, instruction, resource, components, 4u);
        for (std::uint32_t component = 0; component < components; ++component) {
            const auto& access = addresses[component];
            writeBuffer(context, instruction, access.guest, values[component], 32u, both(state, active, access.inBounds));
        }
        return;
    }
    EmitIfCondition(state, active, [&] {
        const auto resource = descriptor(context, instruction, active);
        if (memory.formatted) {
            EmitIfCondition(state, resource.valid, [&] { static_cast<void>(formattedDispatch(context, instruction, resource, components, true, storeData(context, instruction))); });
            if (memory.gpuDescriptor) EmitBdaStoreBarrier(state);
            return;
        }
        const auto values = storeValues(state, storeData(context, instruction), components);
        const auto addresses = dwordAddresses(context, instruction, resource, components, memory.dataBits / 8u);
        const auto writeComponents = [&] {
            for (std::uint32_t component = 0; component < components; ++component) {
                const auto& access = addresses[component];
                EmitIfCondition(state, access.inBounds, [&] { writeBuffer(context, instruction, access.guest, values[component], memory.dataBits); });
            }
        };
        const auto pair = coherentPair(context, instruction, addresses, components);
        if (!pair) {
            writeComponents();
            if (memory.gpuDescriptor) EmitBdaStoreBarrier(state);
            return;
        }
        EmitIfCondition(state, pair->usable, [&] {
            const auto u64 = TypeScalarU64(state);
            const auto high = Binary(state, spv::OpShiftLeftLogical, u64, Unary(state, spv::OpUConvert, u64, values[1]), BdaConstant(state, 32u));
            const auto value = Binary(state, spv::OpBitwiseOr, u64, Unary(state, spv::OpUConvert, u64, values[0]), high);
            const auto pointer = EmitStorageBufferElementPointer(state, pair->wide, pair->index, TypeStorageBufferU64ElementPointer(state));
            state.module.AddFunction(spv::OpAtomicStore, pointer, ConstantU32(state, spv::ScopeDevice), ConstantU32(state, spv::MemorySemanticsMaskNone), value);
        });
        EmitIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), pair->usable), writeComponents);
    });
}

std::uint32_t EmitRuntimeScalarBufferLoad(SpirvValueEmitContext& context, const IrValue& instruction) {
    auto& state = context.state;
    if (std::ranges::find(state.supportedCapabilities, spv::CapabilityInt64) == state.supportedCapabilities.end()) context.Fail(instruction, "scalar buffer bounds require shaderInt64");
    state.module.EmitCapability(spv::CapabilityInt64);
    const auto resource = descriptor(context, instruction, 0u);
    const auto* handle = instruction.Argument(0)->Resolve();
    const auto* cached = cachedFields(context, handle);
    const auto u64 = TypeScalarU64(state);
    const auto u32 = TypeU32(state);
    const bool direct = !context.Memory(instruction).gpuDescriptor;
    const bool runtimeAlignment = direct && runtimeBufferAlignment(state, context.Memory(instruction).resource);
    const bool haveLimit = cached != nullptr && cached->scalarLimit != 0u && cached->scalarStride == resource.stride;
    const bool haveWhole = runtimeAlignment && haveLimit && cached->scalarWhole != 0u;
    std::uint32_t size = 0u;
    if (!haveLimit || (runtimeAlignment && !haveWhole)) {
        size = Select(state, u64, equal(state, resource.stride, ConstantU32(state, 0u)), Unary(state, spv::OpUConvert, u64, resource.records), Binary(state, spv::OpIMul, u64, Unary(state, spv::OpUConvert, u64, resource.stride), Unary(state, spv::OpUConvert, u64, resource.records)));
    }
    const auto limit = haveLimit ? cached->scalarLimit : [&] {
        const auto large = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), size, BdaConstant(state, std::uint64_t{1u} << 32u));
        const auto boundedSize = Select(state, u64, large, BdaConstant(state, std::uint64_t{1u} << 32u), size);
        return Unary(state, spv::OpUConvert, u32, Binary(state, spv::OpShiftRightLogical, u64, boundedSize, BdaConstant(state, 2u)));
    }();
    std::uint32_t whole = 0u;
    if (direct) {
        if (haveWhole) {
            whole = cached->scalarWhole;
        } else {
            const auto first = PipelineSpecialization::BufferBase + context.Memory(instruction).resource * PipelineSpecialization::BufferWords;
            const auto misalignment = runtimeAlignment ? descriptorMisalignment(context, instruction) : state.module.SpecializationConstant(TypeU32(state), first + 3u, 0u);
            const auto tail = runtimeAlignment ? Select(state, u32, resource.valid, EmitAndConstant(state, Unary(state, spv::OpUConvert, u32, size), 3u), ConstantU32(state, 0u)) : state.module.SpecializationConstant(TypeU32(state), first + 2u, 0u);
            whole = both(state, equal(state, misalignment, ConstantU32(state, 0u)), equal(state, tail, ConstantU32(state, 0u)));
        }
    }
    if (!state.module.InHelperFunction() && state.nestedRegionDepth == 0u && state.currentBlock != nullptr && (!haveLimit || (runtimeAlignment && !haveWhole))) {
        auto fields = cached != nullptr ? *cached : RuntimeBufferFields{};
        fields.scalarStride = resource.stride;
        fields.scalarLimit = limit;
        if (runtimeAlignment) fields.scalarWhole = whole;
        fieldCache(context)[descriptorKey(context, *handle)].emplace_back(state.currentBlock, fields);
    }
    const auto& memory = context.Memory(instruction);
    const auto offset = EmitAndConstant(state, context.Arg(instruction, 1u), ~3u);
    const auto immediate = memory.liftedOffsetSlot != MemoryInfo::NoLiftedOffset
        ? EmitAddU32(state, EmitAndConstant(state, EmitShaderDataDwordLoad(state, state.program.Metadata().bindings.LiftedOffsetDword() + memory.liftedOffsetSlot), ~3u), ConstantU32(state, memory.componentIndex * 4u))
        : (memory.offset & ~3u) != 0u ? ConstantU32(state, memory.offset & ~3u) : 0u;
    const auto address = immediate != 0u ? EmitAddU32(state, offset, immediate) : offset;
    const auto noCarry = immediate != 0u ? Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), address, offset) : 0u;
    const ScalarWordRange range{Select(state, u32, resource.valid, limit, ConstantU32(state, 0u)), whole};
    if (direct) return readBuffer(context, instruction, address, 32u, noCarry, &range);
    const auto inRange = Binary(state, spv::OpULessThan, TypeBool(state), Binary(state, spv::OpShiftRightLogical, u32, address, ConstantU32(state, 2u)), range.end);
    return EmitValueOrZeroIfCondition(state, noCarry != 0u ? both(state, noCarry, inRange) : inRange, [&] {
        const auto byte = Unary(state, spv::OpUConvert, u64, address);
        return readBuffer(context, instruction, AddBdaAddress(context, instruction, resource.base, byte, false), 32u);
    });
}

static std::uint32_t RuntimeBufferAtomic(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t bits, bool split, std::uint32_t active, const std::function<std::uint32_t(std::uint32_t, std::uint32_t)>& operation) {
    auto& state = context.state;
    if (bits != 32u && bits != 64u) context.Fail(instruction, "unsupported runtime buffer atomic width");
    if (context.Memory(instruction).gpuDescriptor && (state.bdaAtomicPointerFunction == 0u)) context.Fail(instruction, "BDA atomic functions are missing");
    if (!context.Memory(instruction).gpuDescriptor) {
        if (state.program.Resources().stage == IrShaderStage::TessellationControl) context.Fail(instruction, "BDA fault termination requires a barrier-safe tessellation-control execution protocol");
        if (std::ranges::find(state.supportedCapabilities, spv::CapabilityInt64) == state.supportedCapabilities.end()) context.Fail(instruction, "buffer atomic fault addresses require shaderInt64");
        state.module.EmitCapability(spv::CapabilityInt64);
    }
    const bool wide = bits == 64u && !split;
    const auto type = wide ? TypeU64(state) : TypeU32(state);
    const auto scalar = wide ? TypeScalarU64(state) : TypeU32(state);
    const auto zero = wide ? ConstantU64(state, 0u) : ConstantU32(state, 0u);
    if (!context.Memory(instruction).gpuDescriptor && bits == 32u) {
        const auto resource = descriptor(context, instruction, active);
        const auto access = address(context, instruction, resource, 0u, 4u);
        const auto storage = directAccess(context, instruction);
        const auto byte = EmitAddU32(state, access.guest, storage.byteOffset);
        const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byte, ConstantU32(state, 2u));
        const auto guard = both(state, active, both(state, both(state, access.inBounds, withoutWrap(state, access.guest, byte)), EmitMemoryElementInBounds(state, storage, index)));
        const auto apply = [&] {
            const auto pointer = EmitStorageBufferElementPointer(state, storage, index, TypeStorageBufferElementPointer(state));
            if (state.requirements.bufferAtomicLocks) {
                const auto guest = Binary(state, spv::OpIAdd, TypeScalarU64(state), resource.base, Unary(state, spv::OpUConvert, TypeScalarU64(state), access.guest));
                return lockedAtQword(state, guest, type, zero, [&] { return operation(pointer, 0u); });
            }
            return operation(pointer, 0u);
        };
        if (instruction.HasUses()) return EmitValueOrDefaultIfCondition(state, guard, type, zero, apply);
        EmitIfCondition(state, guard, [&] { static_cast<void>(apply()); });
        return zero;
    }
    return EmitValueOrDefaultIfCondition(state, active, type, zero, [&] {
        const auto resource = descriptor(context, instruction, active);
        const auto access = address(context, instruction, resource, 0u, bits / 8u);
        return EmitValueOrDefaultIfCondition(state, access.inBounds, type, zero, [&] {
            if (!context.Memory(instruction).gpuDescriptor) {
                const auto storage = directAccess(context, instruction, wide);
                const auto byte = EmitAddU32(state, access.guest, storage.byteOffset);
                const auto index = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byte, ConstantU32(state, wide ? 3u : 2u));
                const auto highIndex = split ? EmitAddU32(state, index, ConstantU32(state, 1u)) : index;
                auto valid = both(state, withoutWrap(state, access.guest, byte), EmitMemoryElementInBounds(state, storage, highIndex));
                if (bits == 64u) {
                    const auto unaligned = nonzero(state, EmitAndConstant(state, byte, bits / 8u - 1u));
                    const auto guest = Binary(state, spv::OpIAdd, TypeScalarU64(state), resource.base, Unary(state, spv::OpUConvert, TypeScalarU64(state), access.guest));
                    EmitIfCondition(state, unaligned, [&] {
                        const auto high = Unary(state, spv::OpUConvert, TypeU32(state), Binary(state, spv::OpShiftRightLogical, TypeScalarU64(state), guest, BdaConstant(state, 32u)));
                        RecordBdaFaultWords(state, Unary(state, spv::OpUConvert, TypeU32(state), guest), high, ConstantU32(state, bits / 8u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::Unaligned);
                    });
                    StopBdaInvocationIf(state, unaligned);
                    valid = both(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), valid);
                }
                return EmitValueOrDefaultIfCondition(state, valid, type, zero, [&] {
                    const auto pointer = EmitStorageBufferElementPointer(state, storage, index, wide ? TypeStorageBufferU64ElementPointer(state) : TypeStorageBufferElementPointer(state));
                    if (state.requirements.bufferAtomicLocks) {
                        const auto guest = Binary(state, spv::OpIAdd, TypeScalarU64(state), resource.base, Unary(state, spv::OpUConvert, TypeScalarU64(state), access.guest));
                        return lockedAtQword(state, guest, type, zero, [&] { return operation(pointer, 0u); });
                    }
                    auto result = operation(pointer, 0u);
                    if (split) result = operation(EmitStorageBufferElementPointer(state, storage, highIndex, TypeStorageBufferElementPointer(state)), 1u);
                    return result;
                });
            }
            const auto atomicAt = [&](std::uint32_t guest) {
                const auto physical = state.module.AllocateId();
                state.module.AddFunction(spv::OpFunctionCall, TypeScalarU64(state), physical, state.bdaAtomicPointerFunction, guest, ConstantU32(state, bits / 8u), BdaInstructionPc(state, instruction));
                const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
                return EmitValueOrDefaultIfCondition(state, mapped, type, zero, [&] {
                    const auto pointer = state.module.AllocateId();
                    state.module.AddFunction(spv::OpConvertUToPtr, TypePointer(state, spv::StorageClassPhysicalStorageBuffer, scalar), pointer, physical);
                    auto result = state.requirements.bufferAtomicLocks ? lockedAtQword(state, guest, type, zero, [&] { return operation(pointer, 0u); }) : operation(pointer, 0u);
                    if (split) {
                        const auto high = state.module.AllocateId();
                        state.module.AddFunction(spv::OpIAdd, TypeScalarU64(state), high, physical, BdaConstant(state, 4u));
                        const auto highPointer = state.module.AllocateId();
                        state.module.AddFunction(spv::OpConvertUToPtr, TypePointer(state, spv::StorageClassPhysicalStorageBuffer, scalar), highPointer, high);
                        result = operation(highPointer, 1u);
                    }
                    return result;
                });
            };
            if (bits == 32u) return atomicAt(Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), access.guest, BdaConstant(state, ~std::uint64_t{3u})));
            const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, TypeScalarU64(state), access.guest, BdaConstant(state, bits / 8u - 1u)), BdaConstant(state, 0u));
            faultIf(context, instruction, unaligned, access.guest, bits / 8u, BdaAbi::FaultReason::Unaligned);
            return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), type, zero, [&] { return atomicAt(access.guest); });
        });
    });
}

std::uint32_t EmitRuntimeBufferAtomic(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t bits, std::uint32_t active, const std::function<std::uint32_t(std::uint32_t)>& operation) {
    return RuntimeBufferAtomic(context, instruction, bits, false, active, [&](std::uint32_t pointer, std::uint32_t) { return operation(pointer); });
}

void EmitRuntimeBufferAtomicHalves(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t active, const std::function<void(std::uint32_t)>& operation) {
    static_cast<void>(RuntimeBufferAtomic(context, instruction, 64u, true, active, [&](std::uint32_t pointer, std::uint32_t) {
        operation(pointer);
        return ConstantU32(context.state, 0u);
    }));
}

std::uint32_t EmitRuntimeBufferAtomicPair(SpirvValueEmitContext& context, const IrValue& instruction, std::uint32_t active, const std::function<std::uint32_t(std::uint32_t, std::uint32_t)>& operation) {
    auto& state = context.state;
    if (context.Memory(instruction).gpuDescriptor && (state.bdaAtomicPointerFunction == 0u)) context.Fail(instruction, "BDA atomic functions are missing");
    if (!context.Memory(instruction).gpuDescriptor && state.program.Resources().stage == IrShaderStage::TessellationControl) context.Fail(instruction, "BDA fault termination requires a barrier-safe tessellation-control execution protocol");
    const auto type = TypeU64(state);
    const auto zero = ConstantU64(state, 0u);
    const auto u64 = TypeScalarU64(state);
    return EmitValueOrDefaultIfCondition(state, active, type, zero, [&] {
        const auto resource = descriptor(context, instruction, active);
        const auto access = address(context, instruction, resource, 0u, 8u);
        return EmitValueOrDefaultIfCondition(state, access.inBounds, type, zero, [&] {
            if (!context.Memory(instruction).gpuDescriptor) {
                const auto storage = directAccess(context, instruction);
                const auto byte = EmitAddU32(state, access.guest, storage.byteOffset);
                const auto low = Binary(state, spv::OpShiftRightLogical, TypeU32(state), byte, ConstantU32(state, 2u));
                const auto high = EmitAddU32(state, low, ConstantU32(state, 1u));
                const auto unaligned = nonzero(state, EmitAndConstant(state, byte, 7u));
                const auto guest = Binary(state, spv::OpIAdd, u64, resource.base, Unary(state, spv::OpUConvert, u64, access.guest));
                EmitIfCondition(state, unaligned, [&] {
                    const auto guestHigh = Unary(state, spv::OpUConvert, TypeU32(state), Binary(state, spv::OpShiftRightLogical, u64, guest, BdaConstant(state, 32u)));
                    RecordBdaFaultWords(state, Unary(state, spv::OpUConvert, TypeU32(state), guest), guestHigh, ConstantU32(state, 8u), BdaInstructionPc(state, instruction), BdaAbi::FaultReason::Unaligned);
                });
                StopBdaInvocationIf(state, unaligned);
                const auto valid = both(state, both(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), withoutWrap(state, access.guest, byte)), EmitMemoryElementInBounds(state, storage, high));
                return EmitValueOrDefaultIfCondition(state, valid, type, zero, [&] {
                    const auto lowPointer = EmitStorageBufferElementPointer(state, storage, low, TypeStorageBufferElementPointer(state));
                    const auto highPointer = EmitStorageBufferElementPointer(state, storage, high, TypeStorageBufferElementPointer(state));
                    return lockedAtQword(state, guest, type, zero, [&] { return operation(lowPointer, highPointer); });
                });
            }
            const auto unaligned = Binary(state, spv::OpINotEqual, TypeBool(state), Binary(state, spv::OpBitwiseAnd, u64, access.guest, BdaConstant(state, 7u)), BdaConstant(state, 0u));
            faultIf(context, instruction, unaligned, access.guest, 8u, BdaAbi::FaultReason::Unaligned);
            return EmitValueOrDefaultIfCondition(state, Unary(state, spv::OpLogicalNot, TypeBool(state), unaligned), type, zero, [&] {
                const auto physical = state.module.AllocateId();
                state.module.AddFunction(spv::OpFunctionCall, u64, physical, state.bdaAtomicPointerFunction, access.guest, ConstantU32(state, 8u), BdaInstructionPc(state, instruction));
                const auto mapped = Binary(state, spv::OpINotEqual, TypeBool(state), physical, BdaConstant(state, 0u));
                return EmitValueOrDefaultIfCondition(state, mapped, type, zero, [&] {
                    const auto lowPointer = state.module.AllocateId();
                    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), lowPointer, physical);
                    const auto highPointer = state.module.AllocateId();
                    state.module.AddFunction(spv::OpConvertUToPtr, TypePhysicalU32Pointer(state), highPointer, Binary(state, spv::OpIAdd, u64, physical, BdaConstant(state, 4u)));
                    const auto result = lockedAtQword(state, access.guest, type, zero, [&] { return operation(lowPointer, highPointer); });
                    return result;
                });
            });
        });
    });
}

}
