#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTERSTATE_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVEMITTERSTATE_HPP

#include "SpirvBackend/SpirvModule.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "TexelOffsetLimits.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

inline constexpr std::uint32_t NoImageComponent = 0xffffffffu;
inline constexpr std::uint32_t CondxchgScratchStride = 1u;

struct SpirvInputBinding : StageInput {
    std::uint32_t variableId = 0;
};

struct SpirvOutputBinding : StageOutput {
    std::uint32_t variableId = 0;
    std::uint32_t meshDataVariable = 0;
};

struct RdnaImageDimensionInfo {
    RdnaImageDimension dimension;
    std::uint32_t spirvDimension;
    std::uint32_t coordinateComponents;
    std::uint32_t spatialComponents;
    std::uint32_t arrayed;
    std::uint32_t multisampled;
};

enum class VertexInputScalarKind { Float, Sint, Uint };

struct DppTargetLane {
    std::uint32_t lane = 0;
    std::uint32_t valid = 0;
};

struct ImageSampleLayout {
    std::uint32_t offset = NoImageComponent;
    std::uint32_t dref = NoImageComponent;
    std::uint32_t bias = NoImageComponent;
    std::uint32_t coord = 0;
    std::uint32_t lod = NoImageComponent;
    std::uint32_t clamp = NoImageComponent;
    std::uint32_t gradX = NoImageComponent;
    std::uint32_t gradY = NoImageComponent;
};

struct F32NanSource {
    std::uint32_t bits = 0;
    std::uint32_t magnitude = 0;
    std::uint32_t nan = 0;
    std::uint32_t defaultPayload = 0;
};

struct F32Class {
    std::uint32_t bits = 0;
    std::uint32_t nan = 0;
    std::uint32_t zero = 0;
};

struct MemoryResourceAccess {
    ResourceKind kind = ResourceKind::None;
    std::uint32_t objectPointer = 0;
    std::uint32_t length = 0;
    std::uint32_t indexOffset = 0;
    std::uint32_t byteOffset = 0;
    bool addIndexOffset = false;
    std::uint32_t memoryAccess = 0;
    std::uint32_t misalignment = 0;
};

struct SpirvTableImageVariable {
    DescriptorBindingKind kind = DescriptorBindingKind::Buffers;
    std::uint32_t variable = 0;
};

struct SpirvSwizzleSelector {
    std::uint32_t selector = 0;
    std::uint32_t index = 0;
    std::uint32_t channel = 0;
    std::uint32_t one = 0;
};

struct SpirvTableAccess {
    std::uint32_t element = 0;
    std::uint32_t dword3 = 0;
    std::uint32_t ownExtent = 0;
    std::array<SpirvSwizzleSelector, 4> swizzle{};
    std::uint32_t modeSelector = 0;
    std::uint32_t storeClass = 0;
    std::uint32_t storeQuantize = 0;
    std::array<std::uint32_t, 4> storeChannels{};
    std::vector<std::pair<std::uint32_t, const ImageResource*>> conversionModes;
    std::uint32_t samplerElement = 0;
    std::uint32_t samplerHasIntegerBorder = 0;
    bool active = false;
    bool uniform = false;
    bool bindless = false;
};

struct SpirvBindlessProbe {
    std::uint32_t image = 0;
    std::uint32_t sampler = 0;
    std::uint32_t samplerWords = 0;
    std::uint32_t extra = 0;
    std::uint32_t result = 0;
    std::uint32_t invalid = 0;
    std::uint32_t base = 0;
    std::uint32_t unreadable = 0;
    std::uint32_t samplerUnreadable = 0;
};

struct SpirvInlineSite {
    std::size_t offset = 0;
    std::size_t words = 0;
    std::uint32_t result = 0;
    std::uint32_t merge = 0;
    std::vector<std::uint32_t> arguments;
    std::vector<std::uint32_t> defined;
};

struct SpirvOutlinedRegion {
    std::uint32_t function = 0;
    std::vector<SpirvInlineSite> sites;
};

struct SpirvOutlineScratch {
    std::vector<std::uint32_t> words;
    std::vector<std::size_t> instructions;
    std::vector<std::size_t> idWords;
    std::vector<std::uint32_t> results;
    std::vector<std::uint32_t> arguments;
    std::vector<std::uint32_t> parameterTypes;
    std::vector<std::uint32_t> key;
    SpirvIdTable<bool> defined;
    SpirvIdTable<std::uint32_t> numbers;
    SpirvIdTable<std::uint32_t> renames;
};

struct SpirvEmitterState {
    const ImageResource* runtimeImage = nullptr;
    SpirvTableAccess tableAccess;
    std::map<std::vector<std::uint32_t>, SpirvOutlinedRegion> outlinedRegions;
    SpirvOutlineScratch outlineScratch;
    SpirvEmitterState(const IrProgram& program, const ShaderStageInputInfo& inputInfo);

    SpirvModule module;
    const IrProgram& program;
    ShaderStageInputInfo inputInfo;
    std::unordered_map<const IrValue*, std::optional<std::vector<std::uint32_t>>> normalizedSampleImages;
    std::array<std::uint32_t, 11> tessVariables {};
    std::uint32_t tessInnerVariable = 0;

    SpirvRequirements requirements;
    std::uint32_t laneCount = 1;
    std::uint32_t hostSubgroupSize = 0;
    bool splitSubgroup = false;
    bool spannedWave = false;
    bool wholeWaveWorkgroup = false;
    bool narrowWave = false;
    bool laneFromInvocationIndex = false;
    bool narrowWaveExchange = false;
    bool usedNarrowWaveExchange = false;
    bool spannedAnySubgroup = false;
    bool spannedShuffleThroughMemory = false;
    bool narrowReadFirstLaneExchange = false;
    bool usedNarrowReadFirstLaneExchange = false;
    std::uint32_t narrowReadFirstLaneVariable = 0;
    bool bdaSpanReadInline = false;
    bool laneReadShuffle = false;
    std::uint32_t splitWaves = 1;
    bool allowBdaLookupUnroll = false;
    bool inlineNanRepairs = false;
    bool float16FusedFma = false;
    std::uint32_t spannedExchangeVariable = 0;
    std::uint32_t condxchgScratchVariable = 0;
    std::uint32_t condxchgBaseVariable = 0;
    std::uint32_t condxchgResultVariable = 0;
    std::array<std::uint32_t, 2> wrxchgTmpVariables{};
    std::array<std::array<std::uint32_t, 2>, 2> wrxchgRes32Variables{};
    std::array<std::array<std::uint32_t, 2>, 2> wrxchgRes64Variables{};
    std::uint32_t spannedBallotVariable = 0;
    std::uint32_t spannedBallotParityVariable = 0;
    bool narrowSubgroupClock = false;
    bool float64DenormPreserve = false;
    bool depthRangeRemap = false;
    std::uint32_t depthRemapClipIndex = 0;
    bool registrationModules = false;
    bool runtimeImageHeaps = false;
    bool fragmentDescriptorSet = false;
    bool float16DenormPreserve = false;
    bool coupledF16F64Denorms = false;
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
    std::vector<std::array<std::uint32_t, 3>> meshVertexParameters;
    std::uint32_t meshPositionStaging = 0;
    std::uint32_t meshClipSmooth = 0;
    std::uint32_t meshClipLinear = 0;
    std::uint32_t meshFlatPositions = 0;
    std::uint32_t pixelFlatPositions = 0;
    std::uint32_t meshLayerLocation = 0xffffffffu;
    std::uint32_t meshLayerVariable = 0;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> solvedBarycentrics;
    bool waveLdsMemoryBarriers = false;
    bool deviceScopeLdsMemoryBarriers = false;
    bool ldsLockFences = false;
    bool laneOrderedLdsAtomics = false;
    bool laneOrderRounds = false;
    bool deviceAtomicWorkgroupMemoryBarriers = false;
    bool coherentLoopLoadBarriers = false;
    bool float16WidenNans = false;
    bool float16NarrowNans = false;
    std::unordered_set<const IrValue*> sharedLaneValues;
    std::uint32_t laneHalf = 0;
    bool laneValueShared = false;
    std::uint32_t spirvVersion = 0x00010300u;
    std::span<const std::uint32_t> supportedCapabilities;
    std::span<const std::string_view> supportedExtensions;
    bool nonConstantImageOffsets = false;
    TexelOffsetLimits texelOffsetLimits{};
    bool shaderImageMinLod = false;
    bool tableIndexNonUniform = true;
    std::uint32_t storageBufferVariable = 0;
    std::uint32_t storageBufferU64Variable = 0;
    std::uint32_t storageBufferCoherentVariable = 0;
    std::uint32_t storageBufferU8Variable = 0;
    std::vector<std::uint32_t> memoryByteOffsets;
    std::map<std::array<std::uint32_t, 8>, std::uint32_t> formattedBufferFunctions;
    std::map<std::array<std::uint32_t, 8>, std::uint32_t> formattedGpuBufferFunctions;
    std::unordered_map<const IrValue*, std::uint32_t> formattedLoopLoads;
    struct FaultCheckEntry {
        const IrBlock* block = nullptr;
        std::uint32_t guard = 0;
    };
    std::map<std::vector<std::uint32_t>, std::vector<FaultCheckEntry>> faultChecks;
    std::unordered_map<std::uint32_t, std::unordered_set<const IrBlock*>> checkedSrtGuards;
    std::unordered_map<const IrBlock*, const IrBlock*> faultDominators;
    bool faultCheckDedup = false;
    struct BufferLengthCacheEntry {
        std::uint32_t variable = 0;
        std::uint32_t element = 0;
        const IrBlock* block = nullptr;
        std::uint32_t label = 0;
        bool topLevel = false;
        bool inHelper = false;
        std::uint32_t length = 0;
    };
    std::vector<BufferLengthCacheEntry> bufferLengths;
    std::uint32_t bufferMisalignmentOverride = 0;
    std::uint32_t bufferElementOverride = 0;
    std::uint32_t bufferByteOffsetOverride = 0;
    std::uint32_t nestedRegionDepth = 0;
    std::unordered_set<const IrBlock*> programBlocks;
    std::uint32_t bufferFormatTable = 0;
    std::uint32_t bdaPagetableVariable = 0;
    std::uint32_t bdaTableCountFunction = 0;
    std::uint32_t bdaTableStateVariable = 0;
    std::uint32_t bdaTableCountVariable = 0;
    std::uint32_t faultBufferVariable = 0;
    std::uint32_t bdaPointerFunction = 0;
    // The lookup without fault recording that wide reads try first (see EmitBdaDwordReads); 0 when
    // every read takes the byte path.
    std::uint32_t bdaProbeFunction = 0;
    std::uint32_t bdaWritePointerFunction = 0;
    std::uint32_t bdaWriteProbeFunction = 0;
    std::uint32_t bdaAtomicPointerFunction = 0;
    std::uint32_t bdaStorePageFunction = 0;
    std::uint32_t bdaStorePageSpecialization = 0;
    std::array<std::uint32_t, 2> bdaByteWriteFunctions {};
    std::uint32_t bdaFaultFunction = 0;
    bool nativeF16ModesEmitted = false;
    bool f16DenormPreserveEmitted = false;
    bool f64DenormPreserveEmitted = false;
    std::uint32_t dot2F32F16Function = 0;
    std::array<std::uint32_t, 8> fmaScaleF32Functions{};
    std::array<std::uint32_t, 3> datapathTables {};
    std::array<std::uint32_t, 3> transcendentalTables {};
    std::array<std::uint32_t, 4> transcendentalFunctions {};
    std::uint32_t nanRegionBudget = 0;
    bool spannedUniformScalarBranches = false;
    std::unordered_set<std::uint32_t> spannedBroadcastBlocks;
    std::unordered_map<const IrBlock*, std::unordered_map<std::uint32_t, std::uint32_t>> flattenedSrtLoads;
    std::map<std::pair<bool, std::uint32_t>, std::uint32_t> interpolateFunctions;
    std::map<std::pair<bool, std::uint32_t>, std::uint32_t> fastInterpolateFunctions;
    std::uint32_t pointSampleSnapFunction = 0;
    bool integerInterpolation = false;
    bool integerFloat64 = false;
    std::uint32_t integerAddF64Function = 0;
    std::uint32_t integerMulF64Function = 0;
    std::array<std::uint32_t, 4> roundedAddF64Functions {};
    std::array<std::uint32_t, 4> roundedMulF64Functions {};
    std::array<std::uint32_t, 8> roundedFmaF64Functions {};
    std::array<std::uint32_t, 8> roundedFmaScaleF64Functions {};
    std::uint32_t integerF64FromF32Function = 0;
    std::uint32_t integerF32FromF64Function = 0;
    std::array<std::array<std::uint32_t, 3>, 2> bdaDwordReadFunctions {};
    std::array<std::array<std::uint32_t, 3>, 2> bdaSpanReadFunctions {};
    std::unordered_map<const IrValue*, std::pair<std::uint32_t, std::uint32_t>> bdaGroupedLoads;
    std::unordered_map<const IrValue*, std::pair<std::uint32_t, std::uint32_t>> bdaLoopGroupedLoads;
    struct BdaAnchor {
        std::uint32_t lowRegister = 0;
        std::uint32_t highRegister = 0;
        std::uint32_t size = 0;
        std::uint32_t device = 0;
        std::uint32_t offset = 0;
        std::uint32_t dwordOffset = 0;
    };
    std::vector<BdaAnchor> bdaAnchors;
    std::uint32_t bdaAnchorFunction = 0;
    std::uint32_t bdaStopValue = 0;
    std::uint32_t bdaPcOverride = 0;
    // False for programs with workgroup barriers: faulting BDA accesses then continue (see BdaInvocationsMayStop).
    bool bdaStopsInvocations = true;
    bool bdaFaultMasksWrites = false;
    bool endedWavesStay = false;
    std::uint32_t endedWaveVariable = 0;
    std::array<std::uint32_t, 2> bdaFaultedVariables {};
    bool continueTarget = false;
    // Execution scope of the barriers that keep one guest wave's LDS accesses in program order across
    // host invocations (see WaveLdsScope); 0 when none are emitted.
    std::uint32_t waveLdsScope = 0;
    bool waveStoreBarriers = false;
    bool insideLdsLock = false;
    // Debug aid (APS5_LOOP_GUARD=<exits>): after that many evaluated loop exits an invocation leaves its
    // loops, and the first loop that ran out is reported as a LoopLimit fault instead of hanging the GPU.
    std::uint32_t loopGuardLimit = 0;
    std::uint32_t loopGuardVisits = 0;
    std::uint32_t loopGuardPc = 0;
    std::uint32_t srgbTableVariable = 0;
    std::uint32_t gcnBufferFormatFunction = 0;
    std::uint32_t imageStoreChannelsFunction = 0;
    std::uint32_t gdsU64Variable = 0;
    std::uint32_t gdsVariable = 0;
    std::uint32_t gdsLength = 0;
    std::uint32_t gdsGuestLength = 0;
    std::uint32_t pushConstantVariable = 0;
    std::uint32_t shaderDataStorageVariable = 0;
    std::uint32_t flattenedSrtVariable = 0;
    std::uint32_t ldsVariable = 0;
    std::uint32_t ldsU64Variable = 0;
    std::uint32_t nextWorkgroupOffset = 0;
    std::uint64_t workgroupArrayBytes = 0;
    std::uint64_t meshWorkgroupBytes = 0;
    std::uint32_t ldsBufferVariable = 0;
    std::uint32_t ldsBufferU64Variable = 0;
    std::uint32_t ldsBufferBase = 0;
    bool pixelFunctionLdsBuffer = false;
    std::uint32_t numWorkgroupsVariable = 0;
    std::array<std::uint32_t, 2> scratchVariable {};
    std::uint32_t scratchPoolVariable = 0;
    std::uint32_t scratchPoolSlotVariable = 0;
    std::uint32_t scratchPoolCandidateVariable = 0;
    std::uint32_t scratchPoolWonVariable = 0;
    std::uint32_t scratchPoolSlotCount = 0;
    std::uint32_t scratchPoolSlot = 0;
    std::array<std::uint32_t, 2> scratchPoolLaneBase {};
    std::uint32_t scratchPoolReturns = 0;
    std::array<std::uint32_t, 2> vectorWindowVariable {};
    std::uint32_t vectorWindowIndexed = 0;
    bool windowSelectsRequested = false;
    bool vectorWindowSelects = false;
    std::array<std::vector<std::uint32_t>, 2> vectorWindowSlots {};
    bool meshWindowBuffer = false;
    bool splitState = false;
    bool sharesReadSites = false;
    std::uint32_t splitStateVariable = 0;
    std::uint32_t meshWindowBufferVariable = 0;
    std::uint32_t meshWindowSlotVariable = 0;
    std::uint32_t meshWindowBaseVariable = 0;
    std::unordered_set<const IrValue*> meshWindowBufferStores;
    std::unordered_set<const IrValue*> meshWindowBufferLoads;
    std::array<std::uint32_t, ImageBindingCount> imageVariables {};
    std::uint32_t samplerVariable = 0;
    std::vector<SpirvTableImageVariable> tableImageVariables;
    std::uint32_t tableSamplerVariable = 0;
    std::uint32_t tableMapVariable = 0;
    bool bindlessImages = false;
    bool reuseBindlessProbes = false;
    std::vector<SpirvTableImageVariable> bindlessImageVariables;
    std::uint32_t bindlessSamplerVariable = 0;
    std::uint32_t bindlessHeaderVariable = 0;
    std::array<std::uint32_t, 2> bindlessProbeFunctions {};
    std::array<std::uint32_t, 2> bindlessLookupFunctions {};
    bool bindlessQuadUniform = false;
    bool bindlessHoistPlanned = false;
    std::unordered_map<const IrBlock*, const IrBlock*> bindlessDominators;
    std::unordered_map<const IrBlock*, std::vector<const IrValue*>> bindlessHoistAt;
    std::map<std::vector<std::uint32_t>, std::vector<std::pair<const IrBlock*, SpirvBindlessProbe>>> bindlessHoisted;
    std::map<std::vector<std::uint32_t>, SpirvBindlessProbe> bindlessBlockProbes;
    const IrBlock* bindlessProbeBlock = nullptr;
    std::uint32_t mainFunc = 0;
    std::uint32_t meshGuestFunc = 0;
    std::uint32_t pixelGuestFunc = 0;
    std::uint32_t pixelStopFlag = 0;
    std::map<std::uint32_t, std::uint32_t> exportShadowVariables;
    bool pixelStopStored = false;
    std::uint32_t meshAllocation = 0;
    std::uint32_t meshPrimitiveData = 0;
    std::uint32_t meshPrimitives = 0;
    std::uint32_t meshCull = 0;
    std::uint32_t entryLabel = 0;
    std::uint32_t currentLabel = 0;
    std::uint32_t f32NanSourceLabel = 0;
    std::unordered_map<std::uint32_t, F32NanSource> f32NanSources;
    const IrBlock* currentBlock = nullptr;
    std::unordered_map<const IrBlock*, bool> loopBlocks;
    std::uint32_t pixelValidMaskVariable = 0;
    std::vector<std::uint32_t> mergeValueVariables;
    std::vector<std::uint32_t> mergePendingVariables;
    std::uint32_t quadPixelUncovered = 0;
    std::uint32_t sampleMaskInputVariable = 0;
    std::uint32_t lockHelperVariable = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> sampleMaskCopies;
    std::uint32_t quadSampleCoverage = 0;
    std::uint32_t sampleOrderWord = 0;
    std::uint32_t alphaCoverageVariable = 0;
    std::uint32_t exportedCoverageVariable = 0;
    std::uint32_t subgroupLocalInvocationIdVariable = 0;
    std::uint32_t subgroupIdVariable = 0;
    std::uint32_t cachedSubgroupLocalInvocationId = 0;
    std::uint32_t cachedLocalInvocationIndex = 0;
    std::uint32_t cachedSpannedLane = 0;
    std::uint32_t cachedSpannedHalf = 0;
    std::uint32_t cachedSpannedWaveBase2 = 0;
    std::uint32_t cachedSpannedWaveBase6 = 0;
    std::uint32_t perVertexVariable = 0;
    std::uint32_t barycentricReciprocalWVariable = 0;
    std::uint32_t sampleOffsetTable = 0;
    std::uint32_t pointSizeVariable = 0;
    std::uint32_t clipDistanceVariable = 0;
    std::optional<std::uint32_t> zeroPositionClipIndex;
    std::uint32_t cullDistanceVariable = 0;
    std::uint32_t layerVariable = 0;
    std::uint32_t viewportIndexVariable = 0;
    std::uint32_t depthVariable = 0;
    std::uint32_t sampleMaskVariable = 0;
    std::uint32_t stencilRefVariable = 0;
    std::uint32_t stencilAttachmentVariable = 0;
    bool stencilReplay = false;
    bool stencilReplayLateStore = false;
    std::vector<SpirvInputBinding> inputs;
    std::vector<SpirvOutputBinding> outputs;
    std::vector<std::uint32_t> interfaceVariables;
    std::unordered_map<const IrBlock*, std::uint32_t> labels;
};

class SpirvDefinitionTable {
public:
    [[nodiscard]] const std::uint32_t* Find(const IrValue* value) const {
        const std::uint32_t id = value->Id();
        if (id < slots.size() && slots[id].key == value) return &slots[id].id;
        if (const auto found = overflow.find(value); found != overflow.end()) return &found->second;
        return nullptr;
    }

    [[nodiscard]] bool Contains(const IrValue* value) const {
        return Find(value) != nullptr;
    }

    void Emplace(const IrValue* value, std::uint32_t id) {
        if (Find(value) != nullptr) return;
        if (added != nullptr) added->push_back(value);
        const std::uint32_t index = value->Id();
        if (index >= slots.size()) slots.resize(std::max<std::size_t>(std::size_t{index} + 1u, slots.size() * 2u));
        if (slots[index].key == nullptr) {
            slots[index] = Slot{value, id};
            return;
        }
        overflow.emplace(value, id);
    }

    void RecordAdded(std::vector<const IrValue*>* values) {
        added = values;
    }

    void Erase(const IrValue* value) {
        const std::uint32_t index = value->Id();
        if (index < slots.size() && slots[index].key == value) {
            slots[index] = Slot{};
            return;
        }
        overflow.erase(value);
    }

private:
    struct Slot {
        const IrValue* key = nullptr;
        std::uint32_t id = 0;
    };

    std::vector<Slot> slots;
    std::unordered_map<const IrValue*, std::uint32_t> overflow;
    std::vector<const IrValue*>* added = nullptr;
};

struct RuntimeBufferFields {
    std::uint32_t word1 = 0;
    std::uint32_t stride = 0;
    std::uint32_t swizzle = 0;
    std::uint32_t hasRecords = 0;
    std::uint32_t present = 0;
    std::uint32_t misalignment = 0;
    std::uint32_t word3 = 0;
    std::uint32_t invalid = 0;
    std::uint32_t addTid = 0;
    std::uint32_t indexShift = 0;
    std::uint32_t indices = 0;
    std::uint32_t indexMask = 0;
    std::uint32_t modeZero = 0;
    std::uint32_t modeBelowTwo = 0;
    std::uint32_t modeTwo = 0;
    std::uint32_t formatPresent = 0;
    std::uint32_t scalarStride = 0;
    std::uint32_t scalarLimit = 0;
    std::uint32_t scalarWhole = 0;
};

struct SpirvValueEmitContext {
    explicit SpirvValueEmitContext(SpirvEmitterState& state);

    std::uint32_t Def(const IrValue* value);
    std::uint32_t Arg(const IrValue& inst, std::size_t index);
    std::uint32_t HalfArg(const IrValue& inst, std::size_t index, std::uint32_t half);
    std::uint32_t Ballot(const IrValue* predicate);
    std::uint32_t FirstLane(std::uint32_t ballot);
    std::uint32_t Shuffle(const IrValue& inst, std::size_t index, std::uint32_t lane);
    std::uint32_t ShuffleInHalf(const IrValue& inst, std::size_t index, std::uint32_t lane);
    std::uint32_t Result(const IrValue& inst);
    std::uint32_t Define(const IrValue& inst, std::uint32_t value);
    std::uint32_t ResourceIndex(const IrValue* value, IrOpcode opcode);
    const IrValue* ImageAddress(const IrValue* value);
    const MemoryInfo& Memory(const IrValue& inst) const;
    const ExportInfo& Export(const IrValue& inst) const;
    std::uint32_t Label(const IrBlock* block) const;
    [[noreturn]] void Fail(const char* reason) const;
    [[noreturn]] void Fail(const IrValue& inst, const char* reason) const;

    SpirvEmitterState& state;
    SpirvDefinitionTable definitions;
    std::map<std::array<std::uint32_t, 4>, std::deque<std::pair<const IrBlock*, RuntimeBufferFields>>> bufferFields;
    std::uint32_t scratchU32Variable = 0;
    SpirvValueEmitContext* otherHalf = nullptr;
    std::uint32_t half = 0;
};

struct SpirvDeferredPhiPatch {
    SpirvDeferredPhi phi;
    const IrValue* instruction = nullptr;
    std::uint32_t half = 0;
};

struct StructuredFunctionState {
    std::unordered_map<const IrBlock*, std::uint32_t> blockExitLabels;
    std::vector<SpirvDeferredPhiPatch> deferredPhis;
};

enum class SpirvFormatComponentType {
    Unknown,
    Uint,
    Sint,
    Unorm,
    Snorm,
    Uscaled,
    Sscaled,
    Float,
};

struct SpirvBufferFormatInfo {
    IrBufferFormat format = IrBufferFormat::Invalid;
    SpirvFormatComponentType type = SpirvFormatComponentType::Unknown;
    std::uint32_t componentCount = 0;
    std::uint32_t byteSize = 0;
    std::uint32_t componentBits[4] = {};
    std::uint32_t componentBitOffset[4] = {};
    bool packedBitfield = false;
};

}

#endif
