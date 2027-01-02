#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTER_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTER_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/BindingAllocator.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "TexelOffsetLimits.hpp"
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <span>
#include <string>
#include <string_view>

namespace ShaderRecompiler {

struct SpirvTargetOptions {
    std::uint32_t vulkanVersion;
    std::uint32_t spirvVersion;
    std::uint32_t subgroupSize;
    std::uint32_t bdaAbiVersion;
    std::span<const std::uint32_t> supportedCapabilities;
    std::span<const std::string_view> supportedExtensions;
    bool nonConstantImageOffsets = false;
    TexelOffsetLimits texelOffsetLimits{};
    bool shaderImageMinLod = false;
    bool narrowSubgroupClock = false;
    bool float64DenormPreserve = false;
    bool depthRangeRemap = false;
    bool registrationModules = false;
    bool fragmentDescriptorSet = false;
    bool float16DenormPreserve = false;
    bool coupledF16F64Denorms = false;
    bool spannedWaves = false;
    bool spannedAnySubgroup = false;
    std::array<std::uint32_t, 3> maxWorkgroupSize{};
    std::uint32_t maxWorkgroupInvocations = 0;
    std::uint32_t maxWorkgroupSharedMemoryBytes = 0;
    bool windowSelects = false;
    bool splitWaveGroups = false;
    bool robustBufferAccess2 = false;
    bool exactRobustLoads = false;
    bool float32FlushToZero = false;
    bool float32DenormPreserve = false;
    bool fusedExactArithmetic = false;
    bool fmaFloat16 = false;
    bool fmaFloat32 = false;
    bool meshBarycentricPixel = false;
    bool meshBarycentricVertex = false;
    std::uint32_t barycentricSmoothLocation = 0xffffffffu;
    std::uint32_t barycentricLinearLocation = 0xffffffffu;
    std::uint32_t barycentricPositionsLocation = 0xffffffffu;
    std::vector<std::uint32_t> meshExportedLocations;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> meshPerVertexLocations;
    std::uint32_t meshLayerLocation = 0xffffffffu;
    bool waveLdsMemoryBarriers = false;
    bool largePixelFunctionLdsBuffer = false;
    std::uint32_t pixelFunctionStorageDwords = 4096u;
    bool deviceScopeLdsMemoryBarriers = false;
    bool ldsLockFences = false;
    bool laneOrderedLdsAtomics = false;
    bool deviceAtomicWorkgroupMemoryBarriers = false;
    bool coherentLoopLoadBarriers = false;
    bool meshWindowBuffer = false;
    bool float16WidenNans = false;
    bool float16NarrowNans = false;
    bool meshInlineFunctions = false;
    bool spannedShuffleThroughMemory = false;
    bool spannedUnreachableStays = false;
    bool spannedUnreachableVerify = false;
    bool narrowReadFirstLaneExchange = true;
    bool narrowWaveExchange = true;
    bool bindlessImages = false;
    bool bindlessFragmentSubgroups = true;
    bool twoLaneSpanReadInline = false;
    std::uint32_t sharedBdaSpanLookupReads = 0;
    bool laneReadShuffle = false;
    bool allowBdaLookupUnroll = false;
    bool inlineNanRepairs = false;
    bool float16FusedFma = false;
    bool sharedInt64Atomics = false;
    bool laneFromInvocationIndex = false;
};

struct SpirvEmitInfo {
    bool fullSubgroups = false;
    bool windowSelects = false;
    std::uint32_t groupMultiplier = 1;
    bool functionLdsBuffer = false;
    bool meshWindowBuffer = false;
    std::uint32_t splitStateLanes = 0;
    std::uint32_t scratchPoolSlotDwords = 0;
    bool orderedAppend = false;
    bool anySubgroupSize = false;
    std::uint32_t meshLayerLocation = 0xffffffffu;
    std::string keptPastUnreachable;
};

struct SpannedWaveUnsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct NarrowReadFirstLaneUnsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct NarrowWaveExchangeUnsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct LaneOrderedLdsAtomicsUnsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

class SpirvEmitter {
public:
    [[nodiscard]] std::vector<std::uint32_t> Emit(const IrProgram& program, const CompiledBindingLayout& bindings, const SpirvTargetOptions& target) const;
    [[nodiscard]] std::vector<std::uint32_t> Emit(const IrProgram& program, const ShaderStageInputInfo& inputInfo, const CompiledBindingLayout& bindings, const SpirvTargetOptions& target, SpirvEmitInfo* info = nullptr) const;

};

}

#endif
