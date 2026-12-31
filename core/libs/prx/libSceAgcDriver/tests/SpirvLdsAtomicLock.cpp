#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;

constexpr std::uint32_t DsAddU64 = 0xd9000000u;
constexpr std::uint32_t DsAddU32Hi = 0xd8000004u;
constexpr std::uint32_t DsIncU32Hi = 0xd80c0004u;
constexpr std::uint32_t DsAddU32Trailing = 0xd8000010u;
constexpr std::uint32_t DsAddU32Runtime = 0xd8000000u;
constexpr std::uint32_t DsOperand32Runtime = 0x00000400u;
constexpr std::uint32_t DsOperands = 0x00000201u;
constexpr std::uint32_t DsOperand32 = 0x00000401u;
constexpr std::uint32_t FlatAtomicAddU32 = 0xdcc90000u;
constexpr std::uint32_t FlatAtomicOperands = 0x0a7d0402u;
#if ANYPS5_ENABLE_SPIRV_TOOLS
constexpr std::size_t UnreachableFallbackAdds = 0;
#else
constexpr std::size_t UnreachableFallbackAdds = 1;
#endif

struct LockFence {
    std::uint32_t scope = 0u;
    std::uint32_t semantics = 0u;
    std::size_t accessesBefore = 0;
};

struct LockRegion {
    std::vector<LockFence> fences;
    std::size_t accesses = 0;
};

struct Usage {
    std::vector<LockRegion> regions;
    std::size_t elects = 0;
    std::size_t exchanges = 0;
    std::size_t releases = 0;
    std::size_t storeReleases = 0;
    std::size_t adds = 0;
    bool addBetweenLock = false;
    bool lockInitIsLaneZero = false;
    bool fenceBetweenLock = false;
    bool releaseWithoutReleaseSemantics = false;
};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint32_t> RecompileProgram(std::span<const std::uint32_t> code, bool ldsLockFences, bool sharedInt64Atomics = false, std::uint32_t waveSize = 32u, std::uint32_t subgroupSize = 32u, bool spannedWaves = false, std::uint32_t spirvVersion = 0x00010600u, std::uint32_t ldsSizeDwords = 4u, bool deviceScopeBarriers = false) {
    const std::array<std::uint32_t, 9> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityInt64, spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilityInt64Atomics, spv::CapabilityWorkgroupMemoryExplicitLayoutKHR};
    const std::array<std::uint32_t, 4> userData{};
    const std::array<std::string_view, 3> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_KHR_workgroup_memory_explicit_layout"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = waveSize;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, ldsSizeDwords, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = spirvVersion;
    request.target.subgroupSize = subgroupSize;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = std::span(capabilities).first(sharedInt64Atomics ? 9u : 7u);
    request.target.supportedExtensions = std::span(extensions).first(sharedInt64Atomics ? 3u : 2u);
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.target.ldsLockFences = ldsLockFences;
    request.target.spannedWaves = spannedWaves;
    request.target.sharedInt64Atomics = sharedInt64Atomics;
    request.target.deviceScopeLdsMemoryBarriers = deviceScopeBarriers;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    auto result = Recompile(request);
    Require(!result.spirv.empty(), "the LDS atomic program did not recompile");
    return std::vector<std::uint32_t>(result.spirv.Words().begin(), result.spirv.Words().end());
}

Usage Scan(std::span<const std::uint32_t> words) {
    Usage usage;
    bool locked = false;
    std::uint32_t localIndexVariable = 0u;
    std::uint32_t localIndexLoad = 0u;
    std::uint32_t u32Type = 0u;
    std::uint32_t zero = 0u;
    std::uint32_t laneZeroCondition = 0u;
    std::uint32_t laneZeroBody = 0u;
    std::uint32_t lockPointer = 0u;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::uint32_t faultFunction = 0u;
    bool inFaultFunction = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpName && count >= 3u && std::string_view(reinterpret_cast<const char*>(words.data() + cursor + 2u)) == "record_bda_fault") faultFunction = words[cursor + 1u];
        if (op == spv::OpFunction && count >= 3u) inFaultFunction = words[cursor + 2u] == faultFunction;
        if (inFaultFunction) {
            cursor += count;
            continue;
        }
        if (op == spv::OpDecorate && count >= 4u && words[cursor + 2u] == spv::DecorationBuiltIn && words[cursor + 3u] == spv::BuiltInLocalInvocationIndex) {
            localIndexVariable = words[cursor + 1u];
        }
        if (op == spv::OpTypeInt && count >= 4u && words[cursor + 2u] == 32u && words[cursor + 3u] == 0u) u32Type = words[cursor + 1u];
        if (op == spv::OpConstant && count >= 4u && words[cursor + 1u] == u32Type && words[cursor + 3u] == 0u) zero = words[cursor + 2u];
        if (op == spv::OpLoad && count >= 4u && words[cursor + 3u] == localIndexVariable) localIndexLoad = words[cursor + 2u];
        if (op == spv::OpIEqual && count >= 5u && ((words[cursor + 3u] == localIndexLoad && words[cursor + 4u] == zero) || (words[cursor + 4u] == localIndexLoad && words[cursor + 3u] == zero))) {
            laneZeroCondition = words[cursor + 2u];
        }
        if (op == spv::OpBranchConditional && count >= 4u && words[cursor + 1u] == laneZeroCondition) laneZeroBody = words[cursor + 2u];
        if (op == spv::OpConstant && count == 4) constants[words[cursor + 2]] = words[cursor + 3];
        if (op == spv::OpGroupNonUniformElect) ++usage.elects;
        if (locked && (op == spv::OpLoad || op == spv::OpStore || op == spv::OpAtomicIAdd || op == spv::OpAtomicCompareExchange)) ++usage.regions.back().accesses;
        if (op == spv::OpAtomicCompareExchange) {
            ++usage.exchanges;
            if (!locked) usage.regions.emplace_back();
            locked = true;
            if (count >= 4u) lockPointer = words[cursor + 3u];
        }
        if (op == spv::OpAtomicExchange) {
            ++usage.releases;
            const auto semantics = constants.find(words[cursor + 5]);
            if (semantics == constants.end() || (semantics->second & spv::MemorySemanticsReleaseMask) == 0) usage.releaseWithoutReleaseSemantics = true;
            locked = false;
        }
        if (op == spv::OpAtomicStore) {
            ++usage.storeReleases;
            locked = false;
        }
        if (op == spv::OpMemoryBarrier && locked) {
            usage.fenceBetweenLock = true;
            const auto scope = constants.find(words[cursor + 1]);
            const auto semantics = constants.find(words[cursor + 2]);
            Require(scope != constants.end() && semantics != constants.end(), "a memory barrier inside the workgroup lock has a non-constant scope or semantics");
            usage.regions.back().fences.push_back({scope->second, semantics->second, usage.regions.back().accesses});
        }
        if (op == spv::OpAtomicIAdd) {
            ++usage.adds;
            if (locked) usage.addBetweenLock = true;
        }
        cursor += count;
    }
    std::uint32_t lockBase = 0u;
    std::uint32_t lockIndex = 0u;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        if (op == spv::OpAccessChain && count >= 5u && words[cursor + 2u] == lockPointer) {
            lockBase = words[cursor + 3u];
            lockIndex = words[cursor + 4u];
            break;
        }
        cursor += count;
    }
    std::vector<std::uint32_t> lockPointers{lockPointer};
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        if (op == spv::OpAccessChain && count >= 5u && words[cursor + 3u] == lockBase && words[cursor + 4u] == lockIndex) {
            lockPointers.push_back(words[cursor + 2u]);
        }
        cursor += count;
    }
    bool inLaneZeroBody = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        if (op == spv::OpLabel) inLaneZeroBody = words[cursor + 1u] == laneZeroBody;
        if (inLaneZeroBody && op == spv::OpStore && count >= 3u && std::find(lockPointers.begin(), lockPointers.end(), words[cursor + 1u]) != lockPointers.end()) usage.lockInitIsLaneZero = true;
        if (inLaneZeroBody && (op == spv::OpBranch || op == spv::OpBranchConditional || op == spv::OpReturn)) inLaneZeroBody = false;
        cursor += count;
    }
    return usage;
}

Usage Compile(std::initializer_list<std::uint32_t> body, bool ldsLockFences = false) {
    std::vector<std::uint32_t> code{0x7e020280u, 0x7e0402c1u, 0x7e060280u, 0x7e080281u};
    code.insert(code.end(), body);
    code.insert(code.end(), {0xbf8cc07fu, 0xbf810000u});
    return Scan(RecompileProgram(code, ldsLockFences));
}

void Check64BitOnlyLocks() {
    const auto usage = Compile({DsAddU64, DsOperands});
    Require(usage.elects == 1 && usage.exchanges == 1 && usage.releases == 1, "a ds_add_u64 is not serialised by one elected lane taking the workgroup lock");
    Require(usage.lockInitIsLaneZero, "the workgroup lock is not initialized by only local invocation zero");
    Require(usage.storeReleases == 0 && !usage.releaseWithoutReleaseSemantics, "the workgroup lock is not released by an exchange with release semantics: atomic stores " + std::to_string(usage.storeReleases));
    Require(!usage.fenceBetweenLock, "a ds_add_u64 emits a memory barrier while it holds the workgroup lock");
}

void Check32BitTakesLockWith64Bit() {
    const auto usage = Compile({DsAddU64, DsOperands, DsAddU32Hi, DsOperand32});
    Require(usage.elects == 2 && usage.exchanges == 2 && usage.releases == 2, "ds_add_u32 in a program with ds_add_u64 does not take the workgroup lock: elect " + std::to_string(usage.elects) + ", lock acquire " + std::to_string(usage.exchanges) + ", lock release " + std::to_string(usage.releases) + ", expected 2 each");
    Require(usage.adds == 1 && usage.addBetweenLock, "the 32-bit OpAtomicIAdd is not between the lock acquire and the lock release");
    Require(!usage.fenceBetweenLock, "ds_add_u32 emits a memory barrier while it holds the workgroup lock");
}

void CheckOtherUpdatePathTakesLock() {
    const auto usage = Compile({DsAddU64, DsOperands, DsIncU32Hi, DsOperand32});
    Require(usage.elects == 2 && usage.exchanges >= 2 && usage.releases == 2, "ds_inc_u32 in a program with ds_add_u64 does not take the workgroup lock: elect " + std::to_string(usage.elects) + ", lock release " + std::to_string(usage.releases) + ", expected 2 each");
    Require(!usage.fenceBetweenLock, "ds_inc_u32 emits a memory barrier while it holds the workgroup lock");
}

void CheckFlatAtomicTakesLockWith64Bit() {
    const auto usage = Compile({DsAddU64, DsOperands, FlatAtomicAddU32, FlatAtomicOperands});
    Require(usage.elects == 2, "a 32-bit flat atomic into the LDS aperture in a program with ds_add_u64 does not take the workgroup lock: elect " + std::to_string(usage.elects) + ", expected 2");
    Require(!usage.fenceBetweenLock, "a 32-bit flat atomic into the LDS aperture emits a memory barrier while it holds the workgroup lock");
}

void RequireFencedRegions(const Usage& usage, std::size_t expected, const std::string& name) {
    Require(usage.regions.size() == expected, name + " with LDS lock fences took the workgroup lock " + std::to_string(usage.regions.size()) + " times, expected " + std::to_string(expected));
    for (const auto& region : usage.regions) {
        Require(region.fences.size() == 2, name + " with LDS lock fences emitted " + std::to_string(region.fences.size()) + " memory barriers inside the workgroup lock, expected 2");
        const auto& acquire = region.fences.front();
        const auto& release = region.fences.back();
        Require(acquire.scope == spv::ScopeWorkgroup && release.scope == spv::ScopeWorkgroup, name + " with LDS lock fences emitted a lock fence that is not workgroup scope");
        Require((acquire.semantics & spv::MemorySemanticsAcquireMask) != 0 && (acquire.semantics & spv::MemorySemanticsWorkgroupMemoryMask) != 0, name + " with LDS lock fences does not start its critical section with an acquire fence on workgroup memory");
        Require((release.semantics & spv::MemorySemanticsReleaseMask) != 0 && (release.semantics & spv::MemorySemanticsWorkgroupMemoryMask) != 0, name + " with LDS lock fences does not end its critical section with a release fence on workgroup memory");
        Require(region.accesses != 0 && acquire.accessesBefore == 0 && release.accessesBefore == region.accesses, name + " with LDS lock fences accesses LDS outside the fences inside the workgroup lock");
    }
}

void CheckLockFences() {
    RequireFencedRegions(Compile({DsAddU64, DsOperands}, true), 1, "ds_add_u64");
    const auto mixed = Compile({DsAddU64, DsOperands, DsAddU32Hi, DsOperand32}, true);
    RequireFencedRegions(mixed, 2, "ds_add_u32 with ds_add_u64");
    Require(mixed.adds == 1 && mixed.addBetweenLock, "with LDS lock fences, the 32-bit OpAtomicIAdd is not between the lock acquire and the lock release");
    const auto unfenced = Compile({DsAddU32Hi, DsOperand32}, true);
    Require(unfenced.regions.empty() && !unfenced.fenceBetweenLock, "with LDS lock fences, a program with only ds_add_u32 got a workgroup lock");
}

void CheckFlatAtomicOnlyIsUnchanged() {
    const auto usage = Compile({FlatAtomicAddU32, FlatAtomicOperands});
    Require(usage.elects == 0, "a program with only a 32-bit flat atomic got a workgroup lock: elect " + std::to_string(usage.elects));
}

void Check32BitOnlyIsUnchanged() {
    const auto add = Compile({DsAddU32Hi, DsOperand32});
    Require(add.elects == 0 && add.exchanges == 0 && add.releases == 0 && add.adds == 1, "a program with only ds_add_u32 got a workgroup lock: elect " + std::to_string(add.elects) + ", lock acquire " + std::to_string(add.exchanges) + ", lock release " + std::to_string(add.releases) + ", native add " + std::to_string(add.adds));
    const auto inc = Compile({DsIncU32Hi, DsOperand32});
    Require(inc.elects == 0 && inc.releases == 0, "a program with only ds_inc_u32 got a workgroup lock: elect " + std::to_string(inc.elects) + ", lock release " + std::to_string(inc.releases));
}

void VerifyExplicitLayout(std::span<const std::uint32_t> words, const std::string& label) {
    bool hasExplicitCap = false;
    bool hasInt64AtomicCap = false;
    bool hasExplicitExt = false;
    std::set<std::uint32_t> blocks;
    std::set<std::uint32_t> aliased;
    std::map<std::uint32_t, std::uint32_t> pointerPointee;
    std::map<std::uint32_t, std::uint32_t> pointerStorageClass;
    std::map<std::uint32_t, std::uint32_t> resultTypes;
    std::map<std::uint32_t, std::uint32_t> intWidths;
    std::set<std::uint32_t> casWidths;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> workgroupVars;
    std::uint32_t faultFunction = 0u;
    bool inFaultFunction = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpName && count >= 3u && std::string_view(reinterpret_cast<const char*>(words.data() + cursor + 2u)) == "record_bda_fault") faultFunction = words[cursor + 1u];
        if (op == spv::OpFunction && count >= 3u) inFaultFunction = words[cursor + 2u] == faultFunction;
        if (op == spv::OpCapability && count >= 2u) {
            if (words[cursor + 1u] == spv::CapabilityWorkgroupMemoryExplicitLayoutKHR) hasExplicitCap = true;
            if (words[cursor + 1u] == spv::CapabilityInt64Atomics) hasInt64AtomicCap = true;
        }
        if (op == spv::OpExtension && count >= 2u) {
            if (std::string_view(reinterpret_cast<const char*>(words.data() + cursor + 1u)) == "SPV_KHR_workgroup_memory_explicit_layout") hasExplicitExt = true;
        }
        if (op == spv::OpDecorate && count >= 3u) {
            if (words[cursor + 2u] == spv::DecorationBlock) blocks.insert(words[cursor + 1u]);
            if (words[cursor + 2u] == spv::DecorationAliased) aliased.insert(words[cursor + 1u]);
        }
        if (op == spv::OpTypePointer && count >= 4u) {
            pointerStorageClass[words[cursor + 1u]] = words[cursor + 2u];
            pointerPointee[words[cursor + 1u]] = words[cursor + 3u];
        }
        if (op == spv::OpTypeInt && count >= 4u) intWidths[words[cursor + 1u]] = words[cursor + 2u];
        if (count >= 3u && (op == spv::OpVariable || op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain || op == spv::OpInBoundsPtrAccessChain || op == spv::OpBitcast || op == spv::OpCopyObject || op == spv::OpPhi || op == spv::OpSelect || op == spv::OpConvertUToPtr)) {
            resultTypes[words[cursor + 2u]] = words[cursor + 1u];
        }
        if (op == spv::OpVariable && count >= 4u && words[cursor + 3u] == spv::StorageClassWorkgroup) workgroupVars.emplace_back(words[cursor + 2u], words[cursor + 1u]);
        if (!inFaultFunction && op == spv::OpAtomicCompareExchange && count >= 4u) {
            const auto ptrType = resultTypes.find(words[cursor + 3u]);
            if (ptrType != resultTypes.end()) {
                const auto storage = pointerStorageClass.find(ptrType->second);
                if (storage != pointerStorageClass.end() && storage->second == spv::StorageClassWorkgroup) {
                    casWidths.insert(intWidths.at(words[cursor + 1u]));
                }
            }
        }
        cursor += count;
    }
    Require(hasExplicitCap && hasExplicitExt && hasInt64AtomicCap, label + ": missing explicit layout or int64 atomic capability/extension");
    Require(casWidths.contains(64u) && !casWidths.contains(32u), label + ": expected 64-bit compare-exchange without 32-bit lock compare-exchange");
    Require(workgroupVars.size() >= 2u, label + ": expected aliased LDS workgroup variables");
    for (const auto& [varId, ptrType] : workgroupVars) {
        Require(blocks.contains(pointerPointee.at(ptrType)), label + ": workgroup variable does not point to a Block struct");
        Require(aliased.contains(varId), label + ": workgroup variable is missing Aliased decoration");
    }
}

std::size_t CountNamedVariableAtomics(std::span<const std::uint32_t> words, std::string_view variableName, spv::Op requiredOp = spv::OpNop, bool includePlainLoadStore = false, std::uint32_t loadSemantics = 0u, std::uint32_t loadScope = ~0u) {
    std::uint32_t targetVar = 0u;
    std::map<std::uint32_t, std::uint32_t> constants;
    std::set<std::uint32_t> targetPointers;
    std::uint32_t faultFunction = 0u;
    bool inFaultFunction = false;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        Require(count != 0 && cursor + count <= words.size(), "truncated SPIR-V instruction");
        if (op == spv::OpName && count >= 3u) {
            const std::string_view name(reinterpret_cast<const char*>(words.data() + cursor + 2u));
            if (name == "record_bda_fault") faultFunction = words[cursor + 1u];
            if (name == variableName) targetVar = words[cursor + 1u];
        }
        if (op == spv::OpVariable && count >= 4u && words[cursor + 2u] == targetVar && words[cursor + 3u] == spv::StorageClassWorkgroup) {
            targetPointers.insert(targetVar);
        }
        if (op == spv::OpConstant && count == 4u) constants[words[cursor + 2u]] = words[cursor + 3u];
        cursor += count;
    }
    if (targetPointers.empty()) return 0u;
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> spv::WordCountShift;
            const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
            if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain || op == spv::OpInBoundsPtrAccessChain || op == spv::OpCopyObject || op == spv::OpBitcast) && count >= 4u) {
                if (targetPointers.contains(words[cursor + 3u]) && targetPointers.insert(words[cursor + 2u]).second) changed = true;
            } else if (op == spv::OpSelect && count >= 6u) {
                if ((targetPointers.contains(words[cursor + 4u]) || targetPointers.contains(words[cursor + 5u])) && targetPointers.insert(words[cursor + 2u]).second) changed = true;
            } else if (op == spv::OpPhi && count >= 5u) {
                for (std::size_t operand = 3u; operand + 1u < count; operand += 2u) {
                    if (targetPointers.contains(words[cursor + operand]) && targetPointers.insert(words[cursor + 2u]).second) changed = true;
                }
            }
            cursor += count;
        }
    }
    std::size_t atomics = 0u;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> spv::WordCountShift;
        const auto op = static_cast<spv::Op>(words[cursor] & spv::OpCodeMask);
        if (op == spv::OpFunction && count >= 3u) inFaultFunction = words[cursor + 2u] == faultFunction;
        if (!inFaultFunction && (requiredOp == spv::OpNop || op == requiredOp)) {
            if (op == spv::OpAtomicStore && count >= 2u) {
                if (targetPointers.contains(words[cursor + 1u])) ++atomics;
            } else if (includePlainLoadStore && op == spv::OpStore && count >= 3u) {
                if (targetPointers.contains(words[cursor + 1u])) ++atomics;
            } else if (includePlainLoadStore && op == spv::OpLoad && count >= 4u) {
                if (targetPointers.contains(words[cursor + 3u])) ++atomics;
            } else {
                switch (op) {
                case spv::OpAtomicLoad:
                    if (count >= 6u && targetPointers.contains(words[cursor + 3u])) {
                        const auto semantics = constants.find(words[cursor + 5u]);
                        const auto scope = constants.find(words[cursor + 4u]);
                        const bool semanticsMatch = loadSemantics == 0u || (semantics != constants.end() && (semantics->second & loadSemantics) == loadSemantics);
                        const bool scopeMatch = loadScope == ~0u || (scope != constants.end() && scope->second == loadScope);
                        if (semanticsMatch && scopeMatch) ++atomics;
                    }
                    break;
                case spv::OpAtomicExchange:
                case spv::OpAtomicCompareExchange:
                case spv::OpAtomicCompareExchangeWeak:
                case spv::OpAtomicIIncrement:
                case spv::OpAtomicIDecrement:
                case spv::OpAtomicIAdd:
                case spv::OpAtomicISub:
                case spv::OpAtomicSMin:
                case spv::OpAtomicUMin:
                case spv::OpAtomicSMax:
                case spv::OpAtomicUMax:
                case spv::OpAtomicAnd:
                case spv::OpAtomicOr:
                case spv::OpAtomicXor:
                    if (count >= 4u && targetPointers.contains(words[cursor + 3u])) ++atomics;
                    break;
                default:
                    break;
                }
            }
        }
        cursor += count;
    }
    return atomics;
}

std::size_t CountLdsDword32BitAtomics(std::span<const std::uint32_t> words) {
    return CountNamedVariableAtomics(words, "lds_dwords");
}

void CheckNativeSharedInt64() {
    auto makeCode = [](std::initializer_list<std::uint32_t> body) {
        std::vector<std::uint32_t> code{0x7e020280u, 0x7e0402c1u, 0x7e060280u, 0x7e080281u};
        code.insert(code.end(), body);
        code.insert(code.end(), {0xbf8cc07fu, 0xbf810000u});
        return code;
    };
    const auto only64Words = RecompileProgram(makeCode({DsAddU64, DsOperands}), false, true);
    VerifyExplicitLayout(only64Words, "native 64-bit LDS only");
    const auto only64 = Scan(only64Words);
    Require(only64.elects == 0 && only64.releases == 0 && only64.storeReleases == 0, "native 64-bit LDS emitted lock instructions");

    const auto mixedWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsAddU32Hi, DsOperand32}), false, true);
    VerifyExplicitLayout(mixedWords, "native 64-bit + 32-bit LDS");
    const auto mixed = Scan(mixedWords);
    Require(mixed.elects == 0 && mixed.releases == 0 && mixed.storeReleases == 0 && mixed.adds == 0 && mixed.exchanges >= 2, "native mixed-width LDS did not serialize both atomics through 64-bit CAS");
    Require(CountLdsDword32BitAtomics(mixedWords) == 0u, "native mixed-width LDS kept a 32-bit atomic on lds_dwords");

    const auto mixedIncWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsIncU32Hi, DsOperand32}), false, true);
    VerifyExplicitLayout(mixedIncWords, "native 64-bit + ds_inc_u32 LDS");
    const auto mixedInc = Scan(mixedIncWords);
    Require(mixedInc.elects == 0 && mixedInc.releases == 0 && mixedInc.storeReleases == 0 && mixedInc.exchanges >= 2, "native 64-bit + ds_inc_u32 LDS did not serialize both atomics through 64-bit CAS");
    Require(CountLdsDword32BitAtomics(mixedIncWords) == 0u, "native 64-bit + ds_inc_u32 LDS kept a 32-bit atomic on lds_dwords");

    const auto mixedFlatWords = RecompileProgram(makeCode({DsAddU64, DsOperands, FlatAtomicAddU32, FlatAtomicOperands}), false, true);
    VerifyExplicitLayout(mixedFlatWords, "native 64-bit + flat 32-bit LDS");
    Require(CountNamedVariableAtomics(mixedFlatWords, "lds_u64", spv::OpAtomicCompareExchange) >= 2u, "native 64-bit + flat 32-bit LDS did not serialize both atomics through 64-bit CAS on lds_u64");
    Require(CountLdsDword32BitAtomics(mixedFlatWords) == 0u, "native 64-bit + flat 32-bit LDS kept a 32-bit atomic on lds_dwords");

    const auto oddLdsWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsAddU32Hi, DsOperand32}), false, true, 32u, 32u, false, 0x00010600u, 5u);
    VerifyExplicitLayout(oddLdsWords, "native odd-sized LDS");
    const auto oddLds = Scan(oddLdsWords);
    Require(oddLds.elects == 0 && oddLds.releases == 0 && oddLds.storeReleases == 0 && oddLds.exchanges >= 2 && oddLds.adds == UnreachableFallbackAdds, "native odd-sized LDS did not serialize the paired 32-bit atomic through 64-bit CAS");

    const auto oddTrailingWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsAddU32Trailing, DsOperand32}), false, true, 32u, 32u, false, 0x00010600u, 5u);
    VerifyExplicitLayout(oddTrailingWords, "native odd-sized LDS trailing dword");
    const auto oddTrailing = Scan(oddTrailingWords);
    Require(oddTrailing.elects == 0 && oddTrailing.releases == 0 && oddTrailing.storeReleases == 0 && oddTrailing.exchanges >= 1 && oddTrailing.adds == 1, "native odd-sized LDS did not keep the trailing 32-bit atomic fallback");

    const auto oddRuntimeWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsAddU32Runtime, DsOperand32Runtime}), false, true, 32u, 32u, false, 0x00010600u, 5u);
    VerifyExplicitLayout(oddRuntimeWords, "native odd-sized LDS run-time address");
    const auto oddRuntime = Scan(oddRuntimeWords);
    Require(oddRuntime.elects == 0 && oddRuntime.releases == 0 && oddRuntime.storeReleases == 0 && oddRuntime.exchanges >= 2 && oddRuntime.adds == 1, "native odd-sized LDS with a run-time address did not keep both the paired CAS and the trailing 32-bit atomic fallback");

    constexpr std::uint32_t DsCondxchg32RtnB64 = 0xd9f80010u;
    constexpr std::uint32_t DsCondxchgOperands = 0x0c000b07u;
    const auto orderedWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsCondxchg32RtnB64, DsCondxchgOperands}), false, true, 32u, 32u, false, 0x00010600u, 8u);
    VerifyExplicitLayout(orderedWords, "native ordered LDS exchange");
    Require(CountNamedVariableAtomics(orderedWords, "lds_u64", spv::OpAtomicCompareExchange) >= 2u, "native ordered LDS exchange did not serialize the paired 32-bit update through lds_u64");
    Require(CountNamedVariableAtomics(orderedWords, "lds_u64", spv::OpAtomicLoad, false, spv::MemorySemanticsAcquireMask) >= 1u, "native ordered LDS exchange did not load the old value from lds_u64 with acquire semantics");
    Require(CountNamedVariableAtomics(orderedWords, "lds_u64", spv::OpAtomicLoad, false, spv::MemorySemanticsAcquireMask, spv::ScopeWorkgroup) >= 1u, "native ordered LDS exchange did not load the old value at workgroup scope");
    const auto orderedDeviceWords = RecompileProgram(makeCode({DsAddU64, DsOperands, DsCondxchg32RtnB64, DsCondxchgOperands}), false, true, 32u, 32u, false, 0x00010600u, 8u, true);
    Require(CountNamedVariableAtomics(orderedDeviceWords, "lds_u64", spv::OpAtomicLoad, false, spv::MemorySemanticsAcquireMask, spv::ScopeDevice) >= 1u, "native ordered LDS exchange did not load the old value at device scope with deviceScopeLdsMemoryBarriers");

    const auto plainMixedWords = RecompileProgram(makeCode({DsAddU64, DsOperands, 0xd8340000u, 0x00000100u, 0xd8d80000u, 0x0a000001u, 0xd8000004u, 0x00000a01u}), false, true);
    VerifyExplicitLayout(plainMixedWords, "native 64-bit + plain LDS load/store + 32-bit atomic");
    Require(CountNamedVariableAtomics(plainMixedWords, "lds_dwords", spv::OpNop, true) == 0u, "native even-sized LDS kept plain or atomic accesses on lds_dwords");
    Require(CountNamedVariableAtomics(plainMixedWords, "lds_u64", spv::OpAtomicLoad) >= 1u, "native even-sized LDS did not lower ds_read_b32 to 64-bit OpAtomicLoad");
    Require(CountNamedVariableAtomics(plainMixedWords, "lds_u64", spv::OpAtomicCompareExchange) >= 3u, "native even-sized LDS did not serialize ds_add_u64, ds_write_b32, and ds_add_u32 through 64-bit CAS");

    const auto oddPlainWords = RecompileProgram(makeCode({DsAddU64, DsOperands, 0xd8340010u, 0x00000100u, 0xd8d80010u, 0x0a000001u, DsAddU32Trailing, 0x00000a01u}), false, true, 32u, 32u, false, 0x00010600u, 5u);
    VerifyExplicitLayout(oddPlainWords, "native odd-sized LDS with plain load/store");
    Require(CountNamedVariableAtomics(oddPlainWords, "lds_dwords", spv::OpNop, true) >= 3u, "native odd-sized LDS did not keep trailing load, store, and 32-bit atomic fallback on lds_dwords");

    const auto spannedWords = RecompileProgram(makeCode({DsAddU64, DsOperands, 0xd8340000u, 0x00000100u}), false, true, 64u, 32u, true);
    VerifyExplicitLayout(spannedWords, "native 64-bit LDS with spanned wave64");

    const auto narrowWords = RecompileProgram(makeCode({DsAddU64, DsOperands, 0xd8340000u, 0x00000100u}), false, true, 32u, 8u, false);
    VerifyExplicitLayout(narrowWords, "native 64-bit LDS with narrow subgroup");

    const auto spirv13Words = RecompileProgram(makeCode({DsAddU64, DsOperands}), false, true, 32u, 32u, false, 0x00010300u);
    const auto spirv13 = Scan(spirv13Words);
    Require(spirv13.elects == 1 && spirv13.exchanges == 1 && spirv13.releases == 1, "SPIR-V 1.3 target did not fall back to the workgroup lock for 64-bit LDS atomics");
}

std::uint32_t LocalThreads(std::span<const std::uint32_t> words) {
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> spv::WordCountShift) {
        if ((words[cursor] & spv::OpCodeMask) == spv::OpExecutionMode && words[cursor + 2u] == spv::ExecutionModeLocalSize) return words[cursor + 3u] * words[cursor + 4u] * words[cursor + 5u];
    }
    throw std::runtime_error("the program has no LocalSize");
}

void CheckReturnedValuesKeepOneSubgroup() {
    constexpr std::uint32_t DsAddRtnU32 = 0xd8800000u;
    constexpr std::uint32_t DsAddRtnU64 = 0xd9800000u;
    constexpr std::uint32_t DsWriteB32 = 0xd8340000u;
    constexpr std::uint32_t DsReturnOperands = 0x0a000201u;
    constexpr std::uint32_t DsWriteReturned = 0x00000a01u;
    constexpr std::uint32_t DsWriteOther = 0x00000301u;
    const auto threads = [](std::vector<std::uint32_t> code, bool spanned = true) {
        code.insert(code.begin(), {0x7e020280u, 0x7e040281u, 0x7e060280u});
        code.push_back(0xbf810000u);
        return LocalThreads(RecompileProgram(code, false, false, 64u, 32u, spanned));
    };
    Require(threads({DsAddU32Hi, DsOperands}) == 64u, "a spanned wave64 program whose LDS atomic returns nothing left its spanned form");
    Require(threads({DsAddRtnU32, DsReturnOperands}) == 64u, "a spanned wave64 program that ignores the value of its LDS atomic left its spanned form");
    Require(threads({DsAddRtnU32, DsReturnOperands, DsWriteB32, DsWriteOther}) == 64u, "a spanned wave64 program that stores another value after ds_add_rtn_u32 left its spanned form");
    Require(threads({DsAddRtnU64, DsReturnOperands, DsWriteB32, DsWriteOther}) == 64u, "a spanned wave64 program that stores another value after ds_add_rtn_u64 left its spanned form");
    Require(threads({DsAddRtnU32, DsReturnOperands, DsWriteB32, DsWriteReturned}) == 32u, "a wave64 program that reads the value of ds_add_rtn_u32 spans two host subgroups");
    Require(threads({DsAddRtnU64, DsReturnOperands, DsWriteB32, DsWriteReturned}) == 32u, "a wave64 program that reads the value of ds_add_rtn_u64 spans two host subgroups");
    Require(threads({DsAddRtnU32, DsReturnOperands, DsWriteB32, DsWriteReturned}, false) == 32u, "a wave64 program on a target without spanned waves does not hold two lanes per invocation");
}

}

int main() {
    try {
        Check64BitOnlyLocks();
        Check32BitTakesLockWith64Bit();
        CheckOtherUpdatePathTakesLock();
        CheckFlatAtomicTakesLockWith64Bit();
        CheckFlatAtomicOnlyIsUnchanged();
        Check32BitOnlyIsUnchanged();
        CheckLockFences();
        CheckNativeSharedInt64();
        CheckReturnedValuesKeepOneSubgroup();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "SpirvLdsAtomicLock: %s\n", error.what());
        return 1;
    }
    std::puts("SpirvLdsAtomicLock: 32-bit LDS atomics take the 64-bit workgroup lock only in programs with a 64-bit LDS atomic");
    return 0;
}
