#include "Optimization/PixelScratchLowerer.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {

namespace {

constexpr std::size_t OffsetArgument = 2;
constexpr std::size_t ScalarOffsetArgument = 3;
constexpr std::size_t StoreDataArgument = 4;
constexpr std::uint32_t AddThreadId = 1u << 23u;
constexpr std::uint32_t SwizzleEnable = 1u << 31u;

struct ScratchAccess {
    bool store;
    IrOpcode opcode;
    std::uint32_t components;
};

std::optional<ScratchAccess> scratchAccess(IrOpcode opcode) {
    switch (opcode) {
        case IrOpcode::LoadBufferU8: return ScratchAccess{false, IrOpcode::LoadAddressU8, 1u};
        case IrOpcode::LoadBufferU16: return ScratchAccess{false, IrOpcode::LoadAddressU16, 1u};
        case IrOpcode::LoadBufferU32: return ScratchAccess{false, IrOpcode::LoadAddressU32, 1u};
        case IrOpcode::LoadBufferU32x2: return ScratchAccess{false, IrOpcode::LoadAddressU32, 2u};
        case IrOpcode::LoadBufferU32x3: return ScratchAccess{false, IrOpcode::LoadAddressU32, 3u};
        case IrOpcode::LoadBufferU32x4: return ScratchAccess{false, IrOpcode::LoadAddressU32, 4u};
        case IrOpcode::StoreBufferU8: return ScratchAccess{true, IrOpcode::StoreAddressU8, 1u};
        case IrOpcode::StoreBufferU16: return ScratchAccess{true, IrOpcode::StoreAddressU16, 1u};
        case IrOpcode::StoreBufferU32: return ScratchAccess{true, IrOpcode::StoreAddressU32, 1u};
        case IrOpcode::StoreBufferU32x2: return ScratchAccess{true, IrOpcode::StoreAddressU32, 2u};
        case IrOpcode::StoreBufferU32x3: return ScratchAccess{true, IrOpcode::StoreAddressU32, 3u};
        case IrOpcode::StoreBufferU32x4: return ScratchAccess{true, IrOpcode::StoreAddressU32, 4u};
        default: return std::nullopt;
    }
}

bool isWaveOffset(const IrValue& value, std::uint32_t sgpr) {
    return value.Opcode() == IrOpcode::GetUserData && value.Argument(0)->Register().index == sgpr;
}

bool dependsOnWaveOffset(const IrValue& root, std::uint32_t sgpr) {
    std::vector<const IrValue*> pending{&root};
    std::unordered_set<const IrValue*> seen;
    while (!pending.empty()) {
        const IrValue* value = pending.back()->Resolve();
        pending.pop_back();
        if (value->HasImmediate() || !seen.insert(value).second) continue;
        if (isWaveOffset(*value, sgpr)) return true;
        for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
            if (value->Argument(index)->Type() != IrType::ScalarReg) pending.push_back(value->Argument(index));
        }
    }
    return false;
}

std::optional<std::uint32_t> immediateWord(const IrValue& resource, std::size_t word) {
    const IrValue* value = resource.Argument(word)->Resolve();
    if (!value->HasImmediate() || value->Type() != IrType::U32) return std::nullopt;
    return value->ImmediateU32();
}

IrValue& constant(IrProgram& program, std::uint32_t value) {
    IrValue& result = program.CreateValue(IrOpcode::Void, IrType::U32);
    result.SetImmediateU32(value);
    return result;
}

IrOpcode compositeOpcode(std::uint32_t components, bool extract) {
    constexpr std::array<IrOpcode, 3> constructs{IrOpcode::CompositeConstructU32x2, IrOpcode::CompositeConstructU32x3, IrOpcode::CompositeConstructU32x4};
    constexpr std::array<IrOpcode, 3> extracts{IrOpcode::CompositeExtractU32x2, IrOpcode::CompositeExtractU32x3, IrOpcode::CompositeExtractU32x4};
    return (extract ? extracts : constructs).at(components - 2u);
}

[[noreturn]] void fail(const std::string& reason) {
    throw std::runtime_error("pixel scratch access is unsupported: " + reason);
}

}

PixelScratchLoweringStats PixelScratchLowerer::Lower(IrProgram& program, const PixelScratchLayout& layout) const {
    PixelScratchLoweringStats stats;
    if (layout.offsetSgpr == 0u) return stats;
    std::uint64_t extentBytes = 0;
    for (const auto& block : program.Blocks()) {
        auto& instructions = block->Instructions();
        for (auto position = instructions.begin(); position != instructions.end();) {
            IrValue* inst = *position;
            const IrValue* resource = inst->ArgumentCount() > ScalarOffsetArgument ? inst->Argument(0)->Resolve() : nullptr;
            const auto word3 = resource != nullptr && resource->Opcode() == IrOpcode::GetBufferResource ? immediateWord(*resource, 3) : std::nullopt;
            if (!word3 || (*word3 & AddThreadId) == 0u || !dependsOnWaveOffset(*inst->Argument(ScalarOffsetArgument), layout.offsetSgpr)) {
                ++position;
                continue;
            }
            const auto access = scratchAccess(inst->Opcode());
            const auto flags = inst->Flags<MemoryFlags>();
            const MemoryInfo memory = program.Resources().memoryInfo.at(flags.index);
            if (!access || memory.typed || memory.formatted) fail(std::string(IrOpcodeName(inst->Opcode())) + " is not a raw load or store");
            if (!isWaveOffset(*inst->Argument(ScalarOffsetArgument)->Resolve(), layout.offsetSgpr)) fail("SOFFSET is computed from the wave offset");
            if (memory.idxen) fail("the V# is indexed");
            if (((*word3 >> 30u) & 3u) == 2u) fail("the V# is TYPE 2, a load through it keeps its destination");
            const std::uint32_t indexStride = 8u << ((*word3 >> 21u) & 3u);
            if (indexStride < layout.waveSize) fail("index stride " + std::to_string(indexStride) + " is below the wave size");
            if (const auto word1 = immediateWord(*resource, 1); word1 && (*word1 & SwizzleEnable) == 0u) fail("the V# is not swizzled");
            if (immediateWord(*resource, 2) != 0xffffffffu) fail("the V# has a record limit");

            IrValue* offset = inst->Argument(OffsetArgument)->Resolve();
            const std::uint64_t bytes = static_cast<std::uint64_t>(memory.dataBits / 8u) * access->components;
            if (offset->HasImmediate()) {
                extentBytes = std::max(extentBytes, std::uint64_t{offset->ImmediateU32()} + memory.offset + bytes);
            } else {
                if (layout.laneDwords == 0u) fail("SPI_TMPRING_SIZE.WAVESIZE is zero");
                extentBytes = std::max(extentBytes, std::uint64_t{layout.laneDwords} * 4u);
            }

            std::uint32_t immediateOffset = memory.offset;
            if (!offset->HasImmediate() && immediateOffset != 0u) {
                IrValue& sum = program.CreateValue(IrOpcode::IAdd32, IrType::U32);
                sum.AddArgument(offset);
                sum.AddArgument(&constant(program, immediateOffset));
                block->InsertInstructionBefore(inst, &sum);
                offset = &sum;
                immediateOffset = 0u;
            }

            IrValue& scratch = program.CreateValue(IrOpcode::GetScratchResource, IrOpcodeType(IrOpcode::GetScratchResource));
            block->InsertInstructionBefore(inst, &scratch);
            IrValue* exec = inst->Argument(inst->ArgumentCount() - 1u);
            std::vector<IrValue*> loads;
            for (std::uint32_t component = 0; component < access->components; ++component) {
                MemoryInfo element;
                element.kind = ResourceKind::Scratch;
                element.offset = immediateOffset + component * 4u;
                element.dataBits = memory.dataBits;
                element.dataSigned = memory.dataSigned;
                IrValue* data = access->store ? inst->Argument(StoreDataArgument) : nullptr;
                if (access->store && access->components > 1u) {
                    IrValue& extracted = program.CreateValue(compositeOpcode(access->components, true), IrType::U32);
                    extracted.AddArgument(data);
                    extracted.AddArgument(&constant(program, component));
                    block->InsertInstructionBefore(inst, &extracted);
                    data = &extracted;
                }
                IrValue& lowered = program.CreateValue(access->opcode, IrOpcodeType(access->opcode));
                lowered.AddArgument(&scratch);
                lowered.AddArgument(offset);
                lowered.AddArgument(&constant(program, 0u));
                if (data != nullptr) lowered.AddArgument(data);
                lowered.AddArgument(exec);
                lowered.SetFlags(MemoryFlags{static_cast<std::uint32_t>(program.Resources().memoryInfo.size()), flags.pc});
                program.Resources().memoryInfo.push_back(element);
                block->InsertInstructionBefore(inst, &lowered);
                loads.push_back(&lowered);
            }
            if (!access->store) {
                IrValue* result = loads.front();
                if (loads.size() > 1u) {
                    const IrOpcode opcode = compositeOpcode(access->components, false);
                    result = &program.CreateValue(opcode, IrOpcodeType(opcode));
                    for (IrValue* load : loads) result->AddArgument(load);
                    block->InsertInstructionBefore(inst, result);
                }
                inst->ReplaceAllUsesWith(result);
            }
            inst->Invalidate();
            position = instructions.erase(position);
            inst->SetParent(nullptr);
            ++stats.loweredAccesses;
        }
    }
    const std::uint64_t dwords = (extentBytes + 3u) / 4u;
    if (dwords > layout.maxLaneDwords) fail(std::to_string(dwords) + " dwords per lane exceed the function storage limit of " + std::to_string(layout.maxLaneDwords));
    if (dwords != 0u) program.Info().scratchDwords = static_cast<std::uint32_t>(dwords);

    for (const auto& block : program.Blocks()) {
        for (IrValue* inst : block->Instructions()) {
            if (!isWaveOffset(*inst, layout.offsetSgpr) || !inst->HasUses()) continue;
            inst->ReplaceAllUsesWith(&constant(program, 0u));
            ++stats.zeroedOffsets;
        }
    }
    return stats;
}

}