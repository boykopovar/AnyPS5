#include "SpirvBackend/SpirvEmitter.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvMemory/SpirvBufferAccess.hpp"
#include "SpirvBackend/SpirvMemory/SpirvSubgroup.hpp"
#include <algorithm>
#include <bit>
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <SpirvBackend/SpirvEmitterInstructions.hpp>
#include <SpirvBackend/SpirvEmitterState.hpp>
#include <SpirvBackend/SpirvMemory/SpirvConstants.hpp>
#include <SpirvBackend/SpirvMemory/SpirvTypes.hpp>

namespace ShaderRecompiler
{
    struct SpirvEmitterState;

    namespace {

        std::uint32_t HostInvocationId(SpirvEmitterState& state) {
            if (HostSubgroupSingleLane(state)) return ConstantU32(state, 0u);
            if (!state.module.InHelperFunction() && state.cachedSubgroupLocalInvocationId != 0u) return state.cachedSubgroupLocalInvocationId;
            if (state.laneFromInvocationIndex) {
                const auto index = state.module.AllocateId();
                state.module.AddFunction(spv::OpLoad, TypeU32(state), index, InputVariableForKind(state, StageInputKind::LocalInvocationIndex));
                return EmitBinaryU32(state, spv::OpBitwiseAnd, index, ConstantU32(state, state.hostSubgroupSize - 1u));
            }
            if (state.subgroupLocalInvocationIdVariable == 0) {
                FailEmit("SubgroupLocalInvocationId was not declared before function emission");
            }
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), value, state.subgroupLocalInvocationIdVariable);
            return value;
        }

        std::uint32_t ExchangeLanes(const SpirvEmitterState& state) {
            return state.narrowWaveExchange ? state.program.WaveSize() : 64u;
        }

        std::uint32_t ExchangeLaneBits(const SpirvEmitterState& state) {
            return static_cast<std::uint32_t>(std::countr_zero(ExchangeLanes(state)));
        }

        std::uint32_t SpannedWaveCount(const SpirvEmitterState& state) {
            return std::max(1u, MeshWindowInvocations(state) / ExchangeLanes(state));
        }

        std::uint32_t SpannedWaveSlotIndex(SpirvEmitterState& state, std::uint32_t index, std::uint32_t shift) {
            if (SpannedWaveCount(state) <= 1u) return index;
            if (!state.module.InHelperFunction()) {
                if (shift == 2u && state.cachedSpannedWaveBase2 != 0u) return EmitAddU32(state, state.cachedSpannedWaveBase2, index);
                if (shift == 6u && state.cachedSpannedWaveBase6 != 0u) return EmitAddU32(state, state.cachedSpannedWaveBase6, index);
            }
            const auto wave = EmitBinaryU32(state, spv::OpShiftRightLogical, EmitLocalInvocationIndex(state), ConstantU32(state, ExchangeLaneBits(state)));
            return EmitAddU32(state, EmitBinaryU32(state, spv::OpShiftLeftLogical, wave, ConstantU32(state, shift)), index);
        }

        std::uint32_t NarrowWaveLane(SpirvEmitterState& state) {
            return EmitBinaryU32(state, spv::OpBitwiseAnd, EmitLocalInvocationIndex(state), ConstantU32(state, state.program.WaveSize() - 1u));
        }

        std::uint32_t NarrowWaveBase(SpirvEmitterState& state) {
            return EmitBinaryU32(state, spv::OpISub, NarrowWaveLane(state), HostInvocationId(state));
        }

        std::uint32_t SpannedLane(SpirvEmitterState& state) {
            if (!state.module.InHelperFunction() && state.cachedSpannedLane != 0u) return state.cachedSpannedLane;
            return EmitBinaryU32(state, spv::OpBitwiseAnd, EmitLocalInvocationIndex(state), ConstantU32(state, ExchangeLanes(state) - 1u));
        }

        std::uint32_t SpannedSlot(SpirvEmitterState& state, std::uint32_t index) {
            if (state.spannedExchangeVariable == 0u) {
                state.spannedExchangeVariable = DefineWorkgroupU32Array(state, "wave_exchange", ExchangeLanes(state) * SpannedWaveCount(state));
            }
            return EmitWorkgroupU32ElementPointer(state, state.spannedExchangeVariable, SpannedWaveSlotIndex(state, index, ExchangeLaneBits(state)));
        }

        void SpannedBarrier(SpirvEmitterState& state) {
            state.module.AddFunction(spv::OpControlBarrier, ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsAcquireReleaseMask | spv::MemorySemanticsWorkgroupMemoryMask));
        }

        std::uint32_t SpannedLoad(SpirvEmitterState& state, std::uint32_t index) {
            const auto value = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), value, SpannedSlot(state, index));
            return value;
        }

        std::uint32_t SpannedBallotSlot(SpirvEmitterState& state, std::uint32_t index) {
            if (state.spannedBallotVariable == 0u) {
                state.spannedBallotVariable = DefineWorkgroupU32Array(state, "wave_ballot", 4u * SpannedWaveCount(state));
            }
            return EmitWorkgroupU32ElementPointer(state, state.spannedBallotVariable, SpannedWaveSlotIndex(state, index, 2u));
        }

        std::uint32_t SpannedBallotParity(SpirvEmitterState& state) {
            if (state.spannedBallotParityVariable == 0u) {
                state.spannedBallotParityVariable = state.module.DefineInitializedGlobalVariable(TypePointer(state, spv::StorageClassPrivate, TypeU32(state)), spv::StorageClassPrivate, ConstantU32(state, 0u));
                state.module.AddName(state.spannedBallotParityVariable, "wave_ballot_parity");
            }
            return state.spannedBallotParityVariable;
        }

        void SpannedBallotSmallSubgroups(SpirvEmitterState& state, std::uint32_t result, std::uint32_t predicate) {
            const auto lane = SpannedLane(state);
            SpannedBarrier(state);
            state.module.AddFunction(spv::OpAtomicStore, SpannedSlot(state, EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 1u))), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsMaskNone), ConstantU32(state, 0u));
            SpannedBarrier(state);
            const auto bit = Binary(state, spv::OpShiftLeftLogical, TypeU32(state), ConstantU32(state, 1u), EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 31u)));
            const auto previous = state.module.AllocateId();
            state.module.AddFunction(spv::OpAtomicOr, TypeU32(state), previous, SpannedSlot(state, EmitBinaryU32(state, spv::OpShiftRightLogical, lane, ConstantU32(state, 5u))), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsMaskNone), Select(state, TypeU32(state), predicate, bit, ConstantU32(state, 0u)));
            SpannedBarrier(state);
            const auto low = SpannedLoad(state, ConstantU32(state, 0u));
            const auto high = SpannedLoad(state, ConstantU32(state, 1u));
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), result, low, high, ConstantU32(state, 0u), ConstantU32(state, 0u));
        }

        void SpannedBallot(SpirvEmitterState& state, std::uint32_t result, std::uint32_t predicate) {
            const auto laneHalf = !state.module.InHelperFunction() && state.cachedSpannedHalf != 0u ? state.cachedSpannedHalf : EmitBinaryU32(state, spv::OpShiftRightLogical, SpannedLane(state), ConstantU32(state, 5u));
            const auto native = state.module.AllocateId();
            EmitHostSubgroupBallot(state, native, predicate);
            const auto half = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), half, native, 0u);
            const auto parityVariable = SpannedBallotParity(state);
            const auto base = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), base, parityVariable);
            const auto own = EmitAddU32(state, base, laneHalf);
            state.module.AddFunction(spv::OpAtomicStore, SpannedBallotSlot(state, own), ConstantU32(state, spv::ScopeWorkgroup), ConstantU32(state, spv::MemorySemanticsMaskNone), half);
            SpannedBarrier(state);
            const auto low = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), low, SpannedBallotSlot(state, base));
            const auto high = state.module.AllocateId();
            state.module.AddFunction(spv::OpLoad, TypeU32(state), high, SpannedBallotSlot(state, EmitBinaryU32(state, spv::OpBitwiseOr, base, ConstantU32(state, 1u))));
            state.module.AddFunction(spv::OpStore, parityVariable, EmitBinaryU32(state, spv::OpBitwiseXor, base, ConstantU32(state, 2u)));
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), result, low, high, ConstantU32(state, 0u), ConstantU32(state, 0u));
        }

        void SpannedShuffle(SpirvEmitterState& state, std::uint32_t type, std::uint32_t result, std::uint32_t value, std::uint32_t lane) {
            const bool boolean = type == TypeBool(state);
            if (!boolean && type != TypeU32(state) && type != TypeF32(state)) {
                if (state.narrowWaveExchange) throw NarrowWaveExchangeUnsupported("a wave exchanged through workgroup memory shuffles only 32-bit and boolean values");
                throw SpannedWaveUnsupported("a spanned wave shuffles only 32-bit and boolean values");
            }
            std::uint32_t word = value;
            if (boolean) word = Select(state, TypeU32(state), value, ConstantU32(state, 1u), ConstantU32(state, 0u));
            else if (type != TypeU32(state)) word = Unary(state, spv::OpBitcast, TypeU32(state), value);
            SpannedBarrier(state);
            state.module.AddFunction(spv::OpStore, SpannedSlot(state, SpannedLane(state)), word);
            SpannedBarrier(state);
            const auto read = SpannedLoad(state, EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, ExchangeLanes(state) - 1u)));
            if (boolean) state.module.AddFunction(spv::OpINotEqual, type, result, read, ConstantU32(state, 0u));
            else if (type != TypeU32(state)) state.module.AddFunction(spv::OpBitcast, type, result, read);
            else state.module.AddFunction(spv::OpCopyObject, type, result, read);
        }

    }

    bool HostSubgroupSingleLane(const SpirvEmitterState& state) {
        return state.hostSubgroupSize == 1u;
    }

    void EmitSubgroupBallot(SpirvEmitterState& state, std::uint32_t result, std::uint32_t predicate) {
        if (state.narrowWaveExchange) {
            state.usedNarrowWaveExchange = true;
            SpannedBallotSmallSubgroups(state, result, predicate);
            return;
        }
        if (state.spannedWave) {
            if (state.spannedAnySubgroup) SpannedBallotSmallSubgroups(state, result, predicate);
            else SpannedBallot(state, result, predicate);
            return;
        }
        EmitHostSubgroupBallot(state, result, predicate);
    }

    void EmitHostSubgroupBallot(SpirvEmitterState& state, std::uint32_t result, std::uint32_t predicate) {
        if (HostSubgroupSingleLane(state)) {
            const auto zero = ConstantU32(state, 0u);
            const auto own = Select(state, TypeU32(state), predicate, ConstantU32(state, 1u), zero);
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), result, own, zero, zero, zero);
            return;
        }
        state.module.AddSubgroupBallot(TypeU32Vector(state, 4u), result, ConstantU32(state, spv::ScopeSubgroup), predicate);
    }

    void EmitSubgroupBallotFindLsb(SpirvEmitterState& state, std::uint32_t result, std::uint32_t ballot) {
        if (state.spannedWave || state.narrowWave) {
            const auto low = state.module.AllocateId();
            const auto high = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, ballot, 0u);
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, ballot, 1u);
            const auto lowFirst = state.module.AllocateId();
            const auto highFirst = state.module.AllocateId();
            state.module.AddFunction(spv::OpExtInst, TypeU32(state), lowFirst, GlslStd450(state), GLSLstd450FindILsb, low);
            state.module.AddFunction(spv::OpExtInst, TypeU32(state), highFirst, GlslStd450(state), GLSLstd450FindILsb, high);
            const auto lowActive = Binary(state, spv::OpINotEqual, TypeBool(state), low, ConstantU32(state, 0u));
            state.module.AddFunction(spv::OpSelect, TypeU32(state), result, lowActive, lowFirst, EmitAddU32(state, highFirst, ConstantU32(state, 32u)));
            return;
        }
        if (HostSubgroupSingleLane(state)) {
            const auto own = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), own, ballot, 0u);
            state.module.AddFunction(spv::OpExtInst, TypeU32(state), result, GlslStd450(state), GLSLstd450FindILsb, own);
            return;
        }
        state.module.AddFunction(spv::OpGroupNonUniformBallotFindLSB, TypeU32(state), result, ConstantU32(state, spv::ScopeSubgroup), ballot);
    }

    void EmitSubgroupShuffle(SpirvEmitterState& state, std::uint32_t type, std::uint32_t result, std::uint32_t value, std::uint32_t lane) {
        if (state.narrowWaveExchange) state.usedNarrowWaveExchange = true;
        if (state.spannedWave || state.narrowWaveExchange) {
            SpannedShuffle(state, type, result, value, lane);
            return;
        }
        if (HostSubgroupSingleLane(state)) {
            state.module.AddFunction(spv::OpCopyObject, type, result, value);
            return;
        }
        state.module.AddFunction(spv::OpGroupNonUniformShuffle, type, result, ConstantU32(state, spv::ScopeSubgroup), value, lane);
    }

    bool WaveSumUsable(const SpirvEmitterState& state) {
        if (state.laneReadShuffle || state.spannedWave || HostSubgroupSingleLane(state) || state.program.WaveSize() / state.laneCount > state.hostSubgroupSize) return false;
        const auto supports = [&](spv::Capability capability) {
            return std::find(state.supportedCapabilities.begin(), state.supportedCapabilities.end(), static_cast<std::uint32_t>(capability)) != state.supportedCapabilities.end();
        };
        const bool clustered = std::min(state.hostSubgroupSize, state.program.WaveSize() / state.laneCount) < state.hostSubgroupSize;
        return supports(spv::CapabilityGroupNonUniformArithmetic) && (!clustered || supports(spv::CapabilityGroupNonUniformClustered));
    }

    bool EmitWaveSum(SpirvEmitterState& state, std::uint32_t result, std::uint32_t value) {
        if (!WaveSumUsable(state)) return false;
        const auto cluster = std::min(state.hostSubgroupSize, state.program.WaveSize() / state.laneCount);
        const bool clustered = cluster < state.hostSubgroupSize;
        state.module.EmitCapability(spv::CapabilityGroupNonUniformArithmetic);
        if (!clustered) {
            state.module.AddFunction(spv::OpGroupNonUniformIAdd, TypeU32(state), result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(spv::GroupOperationReduce), value);
            return true;
        }
        state.module.EmitCapability(spv::CapabilityGroupNonUniformClustered);
        state.module.AddFunction(spv::OpGroupNonUniformIAdd, TypeU32(state), result, ConstantU32(state, spv::ScopeSubgroup), static_cast<std::uint32_t>(spv::GroupOperationClusteredReduce), value, ConstantU32(state, cluster));
        return true;
    }

    void EmitSubgroupShuffleInHalf(SpirvEmitterState& state, std::uint32_t type, std::uint32_t result, std::uint32_t value, std::uint32_t lane) {
        if (!state.spannedWave) {
            EmitSubgroupShuffle(state, type, result, value, EmitHostSubgroupLane(state, lane));
            return;
        }
        const bool exchangeable = type == TypeBool(state) || type == TypeU32(state) || type == TypeF32(state);
        if (state.spannedAnySubgroup || (state.spannedShuffleThroughMemory && exchangeable)) {
            const auto half = EmitBinaryU32(state, spv::OpBitwiseAnd, SpannedLane(state), ConstantU32(state, 32u));
            SpannedShuffle(state, type, result, value, EmitBinaryU32(state, spv::OpBitwiseOr, half, EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 31u))));
            return;
        }
        state.module.AddFunction(spv::OpGroupNonUniformShuffle, type, result, ConstantU32(state, spv::ScopeSubgroup), value, EmitBinaryU32(state, spv::OpBitwiseAnd, lane, ConstantU32(state, 31u)));
    }

    void EmitSubgroupElect(SpirvEmitterState& state, std::uint32_t result) {
        if (HostSubgroupSingleLane(state)) {
            state.module.AddFunction(spv::OpCopyObject, TypeBool(state), result, ConstantBool(state, true));
            return;
        }
        state.module.AddFunction(spv::OpGroupNonUniformElect, TypeBool(state), result, ConstantU32(state, spv::ScopeSubgroup));
    }

    std::uint32_t EmitSubgroupLocalInvocationId(SpirvEmitterState& state) {
        if (state.spannedWave) return SpannedLane(state);
        if (state.narrowWave) return NarrowWaveLane(state);
        const auto value = HostInvocationId(state);
        if (state.splitSubgroup) return EmitBinaryU32(state, spv::OpBitwiseAnd, value, ConstantU32(state, 31u));
        return state.laneHalf == 0 ? value : EmitAddU32(state, value, ConstantU32(state, 32));
    }

    std::uint32_t EmitHostSubgroupLane(SpirvEmitterState& state, std::uint32_t lane) {
        if (state.spannedWave || state.narrowWaveExchange) return lane;
        if (state.narrowWave) return EmitBinaryU32(state, spv::OpBitwiseAnd, EmitBinaryU32(state, spv::OpISub, lane, NarrowWaveBase(state)), ConstantU32(state, state.hostSubgroupSize - 1u));
        if (!state.splitSubgroup) return lane;
        const auto base = EmitBinaryU32(state, spv::OpBitwiseAnd, HostInvocationId(state), ConstantU32(state, ~31u));
        return EmitAddU32(state, base, lane);
    }

    std::uint32_t EmitWaveBallot(SpirvEmitterState& state, std::uint32_t ballot) {
        if (state.narrowWaveExchange) return ballot;
        if (state.narrowWave) {
            const auto base = NarrowWaveBase(state);
            const auto own = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), own, ballot, 0u);
            const auto placed = EmitBinaryU32(state, spv::OpShiftLeftLogical, own, EmitBinaryU32(state, spv::OpBitwiseAnd, base, ConstantU32(state, 31u)));
            auto low = placed;
            auto high = ConstantU32(state, 0u);
            if (state.program.WaveSize() == 64u) {
                const auto upper = Binary(state, spv::OpUGreaterThanEqual, TypeBool(state), base, ConstantU32(state, 32u));
                low = Select(state, TypeU32(state), upper, ConstantU32(state, 0u), placed);
                high = Select(state, TypeU32(state), upper, placed, ConstantU32(state, 0u));
            }
            const auto result = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), result, low, high, ConstantU32(state, 0u), ConstantU32(state, 0u));
            return result;
        }
        if (!state.splitSubgroup) return ballot;
        const auto word = EmitBinaryU32(state, spv::OpShiftRightLogical, HostInvocationId(state), ConstantU32(state, 5u));
        const auto mask = state.module.AllocateId();
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpVectorExtractDynamic, TypeU32(state), mask, ballot, word);
        state.module.AddFunction(spv::OpCompositeConstruct, TypeU32Vector(state, 4u), result, mask, ConstantU32(state, 0u), ConstantU32(state, 0u), ConstantU32(state, 0u));
        return result;
    }

    DppTargetLane EmitDppGroupPermTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t control, std::uint32_t laneBits) {
        const std::uint32_t laneMask = (1u << laneBits) - 1u;
        const auto groupBase = state.module.AllocateId();
        const auto lane = state.module.AllocateId();
        const auto shift = state.module.AllocateId();
        const auto selectedRaw = state.module.AllocateId();
        const auto selected = state.module.AllocateId();
        const auto target = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), groupBase, subid, ConstantU32(state, ~laneMask));
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane, subid, ConstantU32(state, laneMask));
        state.module.AddFunction(spv::OpIMul, TypeU32(state), shift, lane, ConstantU32(state, laneBits));
        state.module.AddFunction(spv::OpShiftRightLogical, TypeU32(state), selectedRaw, ConstantU32(state, control), shift);
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), selected, selectedRaw, ConstantU32(state, laneMask));
        state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, groupBase, selected);
        return {target, ConstantBool(state, true)};
    }

    DppTargetLane EmitDppRowShiftTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t amount, bool left) {
        const auto row = state.module.AllocateId();
        const auto lane = state.module.AllocateId();
        const auto laneShifted = state.module.AllocateId();
        const auto target = state.module.AllocateId();
        const auto valid = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), row, subid, ConstantU32(state, 0xfffffff0u));
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane, subid, ConstantU32(state, 15));
        if (left) {
            state.module.AddFunction(spv::OpIAdd, TypeU32(state), laneShifted, lane, ConstantU32(state, amount));
            state.module.AddFunction(spv::OpULessThan, TypeBool(state), valid, lane, ConstantU32(state, 16u - amount));
        } else {
            state.module.AddFunction(spv::OpISub, TypeU32(state), laneShifted, lane, ConstantU32(state, amount));
            state.module.AddFunction(spv::OpUGreaterThanEqual, TypeBool(state), valid, lane, ConstantU32(state, amount));
        }
        state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, row, laneShifted);
        return {target, valid};
    }

    DppTargetLane EmitDppRowRotateRightTargetLane(SpirvEmitterState& state, std::uint32_t subid, std::uint32_t amount) {
        const auto row = state.module.AllocateId();
        const auto lane = state.module.AllocateId();
        const auto inHigh = state.module.AllocateId();
        const auto minus = state.module.AllocateId();
        const auto plus = state.module.AllocateId();
        const auto selected = state.module.AllocateId();
        const auto target = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), row, subid, ConstantU32(state, 0xfffffff0u));
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane, subid, ConstantU32(state, 15));
        state.module.AddFunction(spv::OpUGreaterThanEqual, TypeBool(state), inHigh, lane, ConstantU32(state, amount));
        state.module.AddFunction(spv::OpISub, TypeU32(state), minus, lane, ConstantU32(state, amount));
        state.module.AddFunction(spv::OpIAdd, TypeU32(state), plus, lane, ConstantU32(state, 16u - amount));
        state.module.AddFunction(spv::OpSelect, TypeU32(state), selected, inHigh, minus, plus);
        state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, row, selected);
        return {target, ConstantBool(state, true)};
    }

    DppTargetLane EmitDppMirrorTargetLane(SpirvEmitterState& state, std::uint32_t subid, bool halfRow) {
        const std::uint32_t baseMask = halfRow ? 0xfffffff8u : 0xfffffff0u;
        const std::uint32_t laneMask = halfRow ? 7u : 15u;
        const auto base = state.module.AllocateId();
        const auto lane = state.module.AllocateId();
        const auto mirrored = state.module.AllocateId();
        const auto target = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), base, subid, ConstantU32(state, baseMask));
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), lane, subid, ConstantU32(state, laneMask));
        state.module.AddFunction(spv::OpISub, TypeU32(state), mirrored, ConstantU32(state, laneMask), lane);
        state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, base, mirrored);
        return {target, ConstantBool(state, true)};
    }

    DppTargetLane EmitDppTargetLane(SpirvEmitterState& state, std::uint32_t control) {
        const auto subid = EmitSubgroupLocalInvocationId(state);
        if ((control & DppMoveFlags::Lanes8) != 0u) {
            return EmitDppGroupPermTargetLane(state, subid, control & ~DppMoveFlags::Lanes8, 3u);
        }
        if (control <= 0xffu) {
            return EmitDppGroupPermTargetLane(state, subid, control, 2u);
        }
        if (control >= 0x101u && control <= 0x10fu) {
            return EmitDppRowShiftTargetLane(state, subid, control & 0xfu, true);
        }
        if (control >= 0x111u && control <= 0x11fu) {
            return EmitDppRowShiftTargetLane(state, subid, control & 0xfu, false);
        }
        if (control >= 0x121u && control <= 0x12fu) {
            return EmitDppRowRotateRightTargetLane(state, subid, control & 0xfu);
        }
        if (control == 0x140u) {
            return EmitDppMirrorTargetLane(state, subid, false);
        }
        if (control == 0x141u) {
            return EmitDppMirrorTargetLane(state, subid, true);
        }
        if (control >= 0x150u && control <= 0x15fu) {
            const auto row = state.module.AllocateId();
            const auto target = state.module.AllocateId();
            state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), row, subid, ConstantU32(state, 0xfffffff0u));
            state.module.AddFunction(spv::OpBitwiseOr, TypeU32(state), target, row, ConstantU32(state, control & 0xfu));
            return {target, ConstantBool(state, true)};
        }
        if (control >= 0x160u && control <= 0x16fu) {
            const auto target = state.module.AllocateId();
            state.module.AddFunction(spv::OpBitwiseXor, TypeU32(state), target, subid, ConstantU32(state, control & 0xfu));
            return {target, ConstantBool(state, true)};
        }
        FailEmit("DPP control " + std::to_string(control) + " is not supported");
    }

    bool DppQuadRead(const SpirvEmitterState& state, std::uint32_t control) {
        return control <= 0xffu && StageOf(state) == IrShaderStage::Pixel && !HostSubgroupSingleLane(state) && std::ranges::find(state.supportedCapabilities, static_cast<std::uint32_t>(spv::CapabilityGroupNonUniformQuad)) != state.supportedCapabilities.end();
    }

    std::uint32_t EmitDppQuadRead(SpirvEmitterState& state, std::uint32_t type, std::uint32_t value, std::uint32_t control) {
        state.module.EmitCapability(spv::CapabilityGroupNonUniformQuad);
        if (control == (control & 3u) * 0x55u) {
            const auto broadcast = state.module.AllocateId();
            state.module.AddFunction(spv::OpGroupNonUniformQuadBroadcast, type, broadcast, ConstantU32(state, spv::ScopeSubgroup), value, ConstantU32(state, control & 3u));
            return broadcast;
        }
        const auto quadLane = EmitBinaryU32(state, spv::OpBitwiseAnd, EmitSubgroupLocalInvocationId(state), ConstantU32(state, 3u));
        const auto shift = EmitBinaryU32(state, spv::OpShiftLeftLogical, quadLane, ConstantU32(state, 1u));
        const auto source = EmitBinaryU32(state, spv::OpBitwiseAnd, EmitBinaryU32(state, spv::OpShiftRightLogical, ConstantU32(state, control), shift), ConstantU32(state, 3u));
        std::uint32_t result = 0;
        for (std::uint32_t lane = 0; lane < 4u; ++lane) {
            const auto broadcast = state.module.AllocateId();
            state.module.AddFunction(spv::OpGroupNonUniformQuadBroadcast, type, broadcast, ConstantU32(state, spv::ScopeSubgroup), value, ConstantU32(state, lane));
            result = lane == 0u ? broadcast : Select(state, type, Binary(state, spv::OpIEqual, TypeBool(state), source, ConstantU32(state, lane)), broadcast, result);
        }
        return result;
    }

    std::uint32_t EmitBallotLaneActiveBool(SpirvEmitterState& state, std::uint32_t ballot, std::uint32_t lane) {
        const auto waveSize = state.program.WaveSize();
        const auto low = state.module.AllocateId();
        state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), low, ballot, 0u);
        std::uint32_t mask = low;
        if (waveSize == 64u) {
            const auto high = state.module.AllocateId();
            const auto inHigh = state.module.AllocateId();
            const auto selected = state.module.AllocateId();
            state.module.AddFunction(spv::OpCompositeExtract, TypeU32(state), high, ballot, 1u);
            state.module.AddFunction(spv::OpUGreaterThanEqual, TypeBool(state), inHigh, lane, ConstantU32(state, 32));
            state.module.AddFunction(spv::OpSelect, TypeU32(state), selected, inHigh, high, low);
            mask = selected;
        }
        const auto laneLow = state.module.AllocateId();
        const auto bit = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), laneLow, lane, ConstantU32(state, 31));
        state.module.AddFunction(spv::OpShiftLeftLogical, TypeU32(state), bit, ConstantU32(state, 1), laneLow);
        const auto hit = state.module.AllocateId();
        const auto active = state.module.AllocateId();
        const auto inRange = state.module.AllocateId();
        const auto result = state.module.AllocateId();
        state.module.AddFunction(spv::OpBitwiseAnd, TypeU32(state), hit, mask, bit);
        state.module.AddFunction(spv::OpINotEqual, TypeBool(state), active, hit, ConstantU32(state, 0));
        state.module.AddFunction(spv::OpULessThan, TypeBool(state), inRange, lane, ConstantU32(state, waveSize));
        state.module.AddFunction(spv::OpLogicalAnd, TypeBool(state), result, active, inRange);
        return result;
    }

    std::uint32_t EmitSubgroupLaneActiveBool(SpirvEmitterState& state, std::uint32_t lane) {
        const auto activeBallot = state.module.AllocateId();
        EmitSubgroupBallot(state, activeBallot, ConstantBool(state, true));
        return EmitBallotLaneActiveBool(state, EmitWaveBallot(state, activeBallot), lane);
    }
}
