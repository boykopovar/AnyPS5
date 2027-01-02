#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVANALYSIS_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVANALYSIS_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "SplitStateAbi.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {

struct SpirvRequirements {
    bool subgroupBallot = false;
    bool subgroupShuffle = false;
    bool subgroupLocalInvocationId = false;
    bool readFirstLane = false;
    bool computeDerivatives = false;
    bool neighbourLaneReads = false;
    bool offsetBarycentricReads = false;
    bool imageGatherExtended = false;
    bool functionLds = false;
    bool ldsLock = false;
    bool orderedAppend = false;
    bool ldsBufferInt64Atomics = false;
    bool ldsSharedInt64Atomics = false;
    std::uint32_t functionLdsDwords = 0;
    std::unordered_map<const IrValue*, std::uint32_t> functionLdsAddresses;
    bool functionScratch = false;
    bool pixelValidMask = false;
    bool bufferInt64Atomics = false;
    bool bufferInt64AtomicsExact = false;
    bool bufferInt64AtomicsSplit = false;
    bool addressInt64Atomics = false;
    bool bufferAtomicLocks = false;
    bool coherentBufferPairs = false;
    bool bufferU64View = false;
    bool imageInt64Atomics = false;
    bool gdsInt64Atomics = false;
    bool gdsAtomics = false;
    bool gdsAtomicLocks = false;
    bool imageAtomicLocks = false;
    bool narrowImageAtomicLocks = false;
    bool sharedInt64Atomics = false;
    bool orderedLdsLanes = false;
    bool orderedWriteExchange = false;
    bool float64 = false;
    bool float64NeedsDevice = false;
    bool float64Rounded = false;
    bool float64Interpolation = false;
    bool coherentBuffers = false;
    bool coherentBufferAlias = false;
    bool coherentAddresses = false;
    bool readOnlyStorage = false;
    std::vector<std::uint32_t> capabilities;
    std::vector<std::string> extensions;
};

[[nodiscard]] bool IsSplittableBufferAtomic64(const IrValue* inst);
[[nodiscard]] SpirvRequirements AnalyzeProgramRequirements(const IrProgram& program);
[[nodiscard]] bool IsIntegerFloat64Opcode(IrOpcode opcode);
inline constexpr std::uint32_t FunctionLdsDwordLimit = 8192u;
inline constexpr std::uint32_t PixelFunctionStorageDwords = 4096u;
inline constexpr std::uint32_t PixelFunctionLdsDescriptorSet = 2u;
inline constexpr std::uint32_t MeshWindowDescriptorSet = 3u;
inline constexpr std::uint32_t MeshWindowSlots = 256u;
inline constexpr std::uint32_t MeshWindowHeaderDwords = 4u + MeshWindowSlots;
inline constexpr std::uint32_t MeshWindowSlotDwords = 65536u;
inline constexpr std::uint32_t SplitStateDescriptorSet = SplitStateAbi::DescriptorSet;
inline constexpr std::uint32_t SplitStateCapacityDword = SplitStateAbi::CapacityDword;
inline constexpr std::uint32_t SplitStateGroupBaseDword = SplitStateAbi::GroupBaseDword;
inline constexpr std::uint32_t SplitStateGroupCountDword = SplitStateAbi::GroupCountDword;
inline constexpr std::uint32_t SplitStateGroupListDword = SplitStateAbi::GroupListDword;
inline constexpr std::uint32_t SplitStateGroupListOffsetDword = SplitStateAbi::GroupListOffsetDword;
inline constexpr std::uint32_t SplitStateHeaderDwords = SplitStateAbi::HeaderDwords;
[[nodiscard]] std::uint32_t FunctionLdsDwords(const IrProgram& program);
[[nodiscard]] std::unordered_map<const IrValue*, std::uint32_t> FunctionLdsLaneAddresses(const IrProgram& program, std::uint32_t dwords);
[[nodiscard]] std::unordered_set<const IrValue*> WaveUniformValues(const IrProgram& program);
[[nodiscard]] bool IsWaveMaskBranch(BranchCondition condition);

}

#endif
