#include "CacheKey.hpp"
#include "Recompiler.hpp"
#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint32_t Sop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) {
    return 0xbe800000u | (dst << 16u) | (op << 8u) | src;
}

constexpr std::uint32_t Sop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t src1) {
    return 0x80000000u | (op << 23u) | (dst << 16u) | (src1 << 8u) | src0;
}

constexpr std::uint32_t Vop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) {
    return 0x7e000000u | (dst << 17u) | (op << 9u) | src;
}

constexpr std::uint32_t Vop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t vsrc1) {
    return (op << 25u) | (dst << 17u) | (vsrc1 << 9u) | src0;
}

std::vector<std::uint32_t> BuildMeshBallotShader(bool divergentBarrier) {
    std::vector<std::uint32_t> code;
    const auto emit = [&](std::initializer_list<std::uint32_t> words) {
        code.insert(code.end(), words.begin(), words.end());
    };
    emit({
        0xf40c0204u, 0xfa000000u,
        Sop2(0x20u, 12u, 3u, 0x80u + 24u),
        Sop2(0x0eu, 12u, 12u, 0x80u + 15u),
        Vop2(0x1bu, 1u, 0x80u + 1u, 2u),
        Vop2(0x25u, 7u, 0x80u + 3u, 2u),
        Vop2(0x25u, 7u, 0x80u + 5u, 7u),
        Vop2(0x1au, 7u, 0x80u + 1u, 7u),
        Vop2(0x1du, 7u, 0x100u + 1u, 7u),
        Vop2(0x25u, 7u, 0x80u + 11u, 7u),
        Vop2(0x1bu, 1u, 0x80u + 1u, 7u),
        0x7d8a0280u,
        Sop1(0x10u, 13u, 106u),
        0xd760000eu, ((0x80u + 37u) << 9u) | (0x100u + 7u),
        Vop1(0x02u, 15u, 0x100u + 7u),
    });
    if (divergentBarrier) {
        emit({
            0xbf060c80u,
            0xbf850004u,
            0xd7600010u, ((0x80u + 19u) << 9u) | (0x100u + 2u),
            Sop2(0x00u, 13u, 13u, 16u),
        });
    }
    emit({
        Sop2(0x00u, 13u, 13u, 14u),
        Sop2(0x00u, 13u, 13u, 15u),
        Sop2(0x00u, 13u, 13u, 12u),
        Vop1(0x01u, 6u, 13u),
        0xbf8cc07fu,
        0xe0702000u, 0x80020602u,
        0xbf900009u,
        0xf8000941u, 0x00000000u,
        0xf80008cfu, 0x00000000u,
        0xbf810000u,
    });
    return code;
}

struct ModuleStats {
    std::array<std::uint32_t, 3> localSize{};
    std::uint32_t exchangeLength = 0;
    std::uint32_t ballotLength = 0;
    std::uint32_t workgroupBarriers = 0;
    bool ldsStoreBarrierLoad = false;
    bool allInterfaceVarsListed = true;
    std::string missingVar;
};

ModuleStats InspectModule(std::span<const std::uint32_t> words) {
    ModuleStats stats;
    std::unordered_map<std::uint32_t, std::uint32_t> u32Constants;
    std::unordered_map<std::uint32_t, std::uint32_t> arrayLengths;
    std::unordered_map<std::uint32_t, std::uint32_t> pointerPointees;
    std::unordered_map<std::uint32_t, std::uint32_t> varTypes;
    std::unordered_map<std::uint32_t, std::uint32_t> varStorage;
    std::unordered_map<std::uint32_t, std::string> names;
    std::unordered_set<std::uint32_t> entryInterface;
    std::unordered_set<std::uint32_t> usedVars;
    std::unordered_map<std::uint32_t, std::uint32_t> intWidths;
    std::unordered_map<std::uint32_t, std::uint32_t> valueTypes;
    std::unordered_map<std::uint32_t, std::uint32_t> workgroupRoots;
    struct BlockEvent {
        enum class Kind { Store, Barrier, Load } kind;
        std::uint32_t root = 0;
    };
    struct BasicBlock {
        std::uint32_t id = 0;
        std::vector<BlockEvent> events;
        std::vector<std::uint32_t> successors;
    };
    std::vector<BasicBlock> funcBlocks;
    std::size_t currentBlock = 0;
    bool hasBlock = false;
    bool funcCfgValid = true;
    bool inFunction = false;
    const auto analyzeFunction = [&]() {
        if (!funcCfgValid || funcBlocks.empty()) return;
        std::unordered_map<std::uint32_t, std::size_t> blockIndex;
        for (std::size_t i = 0; i < funcBlocks.size(); ++i) blockIndex[funcBlocks[i].id] = i;
        std::vector<std::vector<std::size_t>> preds(funcBlocks.size());
        std::vector<bool> reachable(funcBlocks.size(), false);
        std::vector<std::size_t> work{0u};
        reachable[0u] = true;
        while (!work.empty()) {
            const std::size_t b = work.back();
            work.pop_back();
            for (const std::uint32_t succId : funcBlocks[b].successors) {
                const auto found = blockIndex.find(succId);
                if (found == blockIndex.end()) continue;
                preds[found->second].push_back(b);
                if (!reachable[found->second]) {
                    reachable[found->second] = true;
                    work.push_back(found->second);
                }
            }
        }
        std::vector<std::unordered_set<std::uint32_t>> outStored(funcBlocks.size());
        std::vector<std::unordered_set<std::uint32_t>> outMay(funcBlocks.size());
        const auto computeIn = [&](std::size_t i, std::unordered_set<std::uint32_t>& inStored, std::unordered_set<std::uint32_t>& inMay) {
            inStored.clear();
            inMay.clear();
            for (const std::size_t pred : preds[i]) {
                inStored.insert(outStored[pred].begin(), outStored[pred].end());
                inMay.insert(outMay[pred].begin(), outMay[pred].end());
            }
        };
        const auto transfer = [](const BasicBlock& block, std::unordered_set<std::uint32_t>& mayStored, std::unordered_set<std::uint32_t>& mayUnbarriered) {
            for (const auto& ev : block.events) {
                if (ev.kind == BlockEvent::Kind::Store) {
                    mayStored.insert(ev.root);
                    mayUnbarriered.insert(ev.root);
                } else if (ev.kind == BlockEvent::Kind::Barrier) {
                    mayUnbarriered.clear();
                }
            }
        };
        bool changed = true;
        std::unordered_set<std::uint32_t> curStored;
        std::unordered_set<std::uint32_t> curMay;
        while (changed) {
            changed = false;
            for (std::size_t i = 0; i < funcBlocks.size(); ++i) {
                if (!reachable[i]) continue;
                computeIn(i, curStored, curMay);
                transfer(funcBlocks[i], curStored, curMay);
                if (curStored != outStored[i] || curMay != outMay[i]) {
                    outStored[i] = curStored;
                    outMay[i] = curMay;
                    changed = true;
                }
            }
        }
        for (std::size_t i = 0; i < funcBlocks.size(); ++i) {
            if (!reachable[i]) continue;
            computeIn(i, curStored, curMay);
            for (const auto& ev : funcBlocks[i].events) {
                if (ev.kind == BlockEvent::Kind::Store) {
                    curStored.insert(ev.root);
                    curMay.insert(ev.root);
                } else if (ev.kind == BlockEvent::Kind::Barrier) {
                    curMay.clear();
                } else if (curStored.contains(ev.root) && !curMay.contains(ev.root)) {
                    stats.ldsStoreBarrierLoad = true;
                }
            }
        }
    };
    for (std::size_t at = 5; at < words.size();) {
        const std::uint32_t wc = words[at] >> 16u;
        require(wc != 0u && at + wc <= words.size(), "malformed SPIR-V instruction");
        const auto op = static_cast<spv::Op>(words[at] & 0xffffu);
        const auto inst = words.subspan(at, wc);
        at += wc;
        if (op == spv::OpEntryPoint && wc >= 4u) {
            std::size_t i = 3u;
            while (i < wc) {
                const std::uint32_t w = inst[i++];
                if ((w & 0xffu) == 0u || ((w >> 8u) & 0xffu) == 0u || ((w >> 16u) & 0xffu) == 0u || ((w >> 24u) & 0xffu) == 0u) break;
            }
            for (; i < wc; ++i) entryInterface.insert(inst[i]);
        } else if (op == spv::OpExecutionMode && wc >= 6u && static_cast<spv::ExecutionMode>(inst[2]) == spv::ExecutionModeLocalSize) {
            stats.localSize = {inst[3], inst[4], inst[5]};
        } else if (op == spv::OpName && wc >= 3u) {
            std::string name;
            for (std::size_t i = 2u; i < wc; ++i) {
                for (unsigned byte = 0u; byte < 4u; ++byte) {
                    const char c = static_cast<char>((inst[i] >> (byte * 8u)) & 0xffu);
                    if (c == '\0') break;
                    name.push_back(c);
                }
            }
            names[inst[1]] = std::move(name);
        } else if (op == spv::OpTypeInt && wc == 4u) {
            intWidths[inst[1]] = inst[2];
        } else if (op == spv::OpConstant && wc == 4u) {
            u32Constants[inst[2]] = inst[3];
            valueTypes[inst[2]] = inst[1];
        } else if (op == spv::OpTypeArray && wc == 4u) {
            if (const auto found = u32Constants.find(inst[3]); found != u32Constants.end()) {
                arrayLengths[inst[1]] = found->second;
            }
        } else if (op == spv::OpTypePointer && wc == 4u) {
            pointerPointees[inst[1]] = inst[3];
        } else if (op == spv::OpVariable && wc >= 4u) {
            varTypes[inst[2]] = inst[1];
            varStorage[inst[2]] = inst[3];
            if (inst[3] == spv::StorageClassWorkgroup) workgroupRoots[inst[2]] = inst[2];
            if (const auto found = names.find(inst[2]); found != names.end()) {
                const auto pointee = pointerPointees.find(inst[1]);
                const auto len = pointee != pointerPointees.end() ? arrayLengths.find(pointee->second) : arrayLengths.end();
                if (len != arrayLengths.end()) {
                    if (found->second == "wave_exchange") stats.exchangeLength = len->second;
                    if (found->second == "wave_ballot") stats.ballotLength = len->second;
                }
            }
        } else if (op == spv::OpControlBarrier && wc >= 4u) {
            const auto execScope = u32Constants.find(inst[1]);
            const auto memScope = u32Constants.find(inst[2]);
            const auto semantics = u32Constants.find(inst[3]);
            if (execScope != u32Constants.end() && execScope->second == spv::ScopeWorkgroup && memScope != u32Constants.end() && memScope->second == spv::ScopeWorkgroup && semantics != u32Constants.end() && (semantics->second & spv::MemorySemanticsWorkgroupMemoryMask) != 0u && (semantics->second & spv::MemorySemanticsAcquireReleaseMask) != 0u) {
                ++stats.workgroupBarriers;
                if (inFunction && hasBlock) funcBlocks[currentBlock].events.push_back({BlockEvent::Kind::Barrier, 0u});
            }
        } else if (op == spv::OpFunction) {
            inFunction = true;
            funcBlocks.clear();
            hasBlock = false;
            funcCfgValid = true;
        } else if (op == spv::OpFunctionEnd) {
            analyzeFunction();
            inFunction = false;
            funcBlocks.clear();
            hasBlock = false;
        } else if (op == spv::OpLabel && wc >= 2u && inFunction) {
            currentBlock = funcBlocks.size();
            funcBlocks.push_back({inst[1], {}, {}});
            hasBlock = true;
        } else if (inFunction) {
            bool hasResult = false;
            bool hasType = false;
            spv::HasResultAndType(op, &hasResult, &hasType);
            if (hasResult && hasType && wc >= 3u) valueTypes[inst[2]] = inst[1];
            if (hasBlock) {
                if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain) && wc >= 4u) {
                    if (const auto root = workgroupRoots.find(inst[3]); root != workgroupRoots.end()) {
                        workgroupRoots[inst[2]] = root->second;
                    }
                } else if (op == spv::OpStore && wc >= 3u) {
                    if (const auto root = workgroupRoots.find(inst[1]); root != workgroupRoots.end()) {
                        funcBlocks[currentBlock].events.push_back({BlockEvent::Kind::Store, root->second});
                    }
                } else if (op == spv::OpLoad && wc >= 4u) {
                    if (const auto root = workgroupRoots.find(inst[3]); root != workgroupRoots.end()) {
                        funcBlocks[currentBlock].events.push_back({BlockEvent::Kind::Load, root->second});
                    }
                } else if (op == spv::OpBranch && wc >= 2u) {
                    funcBlocks[currentBlock].successors.push_back(inst[1]);
                } else if (op == spv::OpBranchConditional && wc >= 4u) {
                    funcBlocks[currentBlock].successors.push_back(inst[2]);
                    funcBlocks[currentBlock].successors.push_back(inst[3]);
                } else if (op == spv::OpSwitch && wc >= 3u) {
                    funcBlocks[currentBlock].successors.push_back(inst[2]);
                    const auto typeIt = valueTypes.find(inst[1]);
                    const auto widthIt = typeIt != valueTypes.end() ? intWidths.find(typeIt->second) : intWidths.end();
                    if (widthIt == intWidths.end() || widthIt->second == 0u) {
                        funcCfgValid = false;
                    } else {
                        const std::size_t litWords = (widthIt->second + 31u) / 32u;
                        for (std::size_t i = 3u; i + litWords < wc; i += litWords + 1u) {
                            funcBlocks[currentBlock].successors.push_back(inst[i + litWords]);
                        }
                    }
                }
            }
            const std::size_t first = 1u + (hasType ? 1u : 0u) + (hasResult ? 1u : 0u);
            for (std::size_t i = first; i < wc; ++i) {
                if (const auto st = varStorage.find(inst[i]); st != varStorage.end() && st->second != spv::StorageClassFunction) {
                    usedVars.insert(inst[i]);
                }
            }
        }
    }
    for (const auto id : usedVars) {
        if (!entryInterface.contains(id)) {
            stats.allInterfaceVarsListed = false;
            stats.missingVar = names.contains(id) ? names[id] : std::to_string(id);
            break;
        }
    }
    return stats;
}

std::vector<std::uint32_t> BuildMeshLdsShader(bool divergent) {
    std::vector<std::uint32_t> code;
    const auto emit = [&](std::initializer_list<std::uint32_t> words) {
        code.insert(code.end(), words.begin(), words.end());
    };
    emit({
        0xf40c0204u, 0xfa000000u,
        Vop2(0x1bu, 1u, 0x80u + 63u, 2u),
        Vop2(0x1au, 3u, 0x80u + 2u, 1u),
        Vop2(0x1du, 4u, 0x80u + 32u, 1u),
        Vop2(0x1au, 4u, 0x80u + 2u, 4u),
    });
    if (divergent) {
        emit({
            0x7d860480u + 32u,
            Sop1(0x24u, 16u, 106u),
            0xbf880004u,
        });
    }
    emit({
        0xd8340000u, 0x00000103u,
        0xd8d80000u, 0x05000004u,
    });
    if (divergent) {
        emit({
            Sop1(0x04u, 126u, 16u),
        });
    }
    emit({
        0xbf8cc07fu,
        0xe0702000u, 0x80020502u,
        0xbf900009u,
        0xf8000941u, 0x00000000u,
        0xf80008cfu, 0x00000000u,
        0xbf810000u,
    });
    return code;
}

ShaderRecompiler::RecompileRequest MakeRequest(std::span<const std::uint32_t> code, std::uint32_t threads, std::uint32_t maxInvocations, std::uint32_t maxSharedBytes, std::uint32_t ldsDwords, bool meshSpanned, bool anySubgroup) {
    using namespace ShaderRecompiler;
    static constexpr std::array<std::uint32_t, 5> capabilities{
        spv::CapabilityMeshShadingEXT,
        spv::CapabilityGroupNonUniform,
        spv::CapabilityGroupNonUniformBallot,
        spv::CapabilityGroupNonUniformShuffle,
        spv::CapabilityGroupNonUniformArithmetic,
    };
    static constexpr std::array<std::string_view, 1> extensions{"SPV_EXT_mesh_shader"};
    static constexpr std::array<std::uint32_t, 12> userData{};
    RecompileRequest request{};
    request.shader = {ShaderStage::Mesh, 0x20000u, code, 0, {}};
    request.context.waveSize = 64u;
    request.context.vertex = ShaderVertexStageInfo{};
    request.context.userData = userData;
    request.target.vulkanVersion = 0x00402000u;
    request.target.spirvVersion = 0x00010400u;
    request.target.subgroupSize = 32u;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024u;
    request.target.maxWorkgroupSharedMemoryBytes = 32768u;
    request.target.meshSpannedWaves = meshSpanned;
    request.target.spannedAnySubgroup = anySubgroup;
    request.target.mesh = MeshTargetLimits{{maxInvocations, 1u, 1u}, maxInvocations, maxSharedBytes, 256u, 256u, 128u, 32768u, 1u, 1u};
    request.layout.pushConstantSizeBytes = 128u;
    const std::uint32_t prims = threads / 4u;
    const std::uint32_t verts = prims * 3u;
    request.graphics = GraphicsCompileContext{0u, {}, MeshConfiguration{4u, prims, verts, verts, prims, threads, ldsDwords, 0u, 4u}, std::nullopt, {0u, 0u, 0u, 1u}};
    request.useCache = false;
    return request;
}

}

int main() {
    try {
        const auto code = BuildMeshBallotShader(false);
        const auto divergentCode = BuildMeshBallotShader(true);

        for (const std::uint32_t waves : {1u, 2u, 4u}) {
            const std::uint32_t threads = waves * 64u;
            const std::uint32_t maxInv = waves == 4u ? 1024u : 128u;
            const auto spanned = ShaderRecompiler::Recompile(MakeRequest(code, threads, maxInv, 32768u, 0u, true, false));
            const auto twoLane = ShaderRecompiler::Recompile(MakeRequest(code, threads, maxInv, 32768u, 0u, false, false));
            require(spanned.fullSubgroups, std::to_string(waves) + "-wave mesh did not span");
            require(!twoLane.fullSubgroups, std::to_string(waves) + "-wave two-lane mesh unexpectedly spanned");
            require(spanned.hostSubgroupSize == 32u, std::to_string(waves) + "-wave mesh lost hostSubgroupSize=32");
            const auto stats = InspectModule(spanned.spirv.Words());
            require(stats.localSize == std::array<std::uint32_t, 3>{threads, 1u, 1u}, std::to_string(waves) + "-wave LocalSize mismatch");
            require(stats.exchangeLength == threads, std::to_string(waves) + "-wave wave_exchange length mismatch: " + std::to_string(stats.exchangeLength));
            require(stats.ballotLength == waves * 4u, std::to_string(waves) + "-wave wave_ballot length mismatch: " + std::to_string(stats.ballotLength));
            require(stats.allInterfaceVarsListed, std::to_string(waves) + "-wave missing SPIR-V 1.4 interface variable: " + stats.missingVar);
            require(spanned.spirv.size() < twoLane.spirv.size(), std::to_string(waves) + "-wave spanned SPIR-V was not smaller than two-lane (" + std::to_string(spanned.spirv.size()) + " vs " + std::to_string(twoLane.spirv.size()) + ")");
            std::cout << waves << "-wave mesh: spanned=" << spanned.spirv.size() << " words, two-lane=" << twoLane.spirv.size() << " words\n";
        }

        {
            const auto limited = ShaderRecompiler::Recompile(MakeRequest(code, 256u, 128u, 32768u, 0u, true, false));
            const auto stats = InspectModule(limited.spirv.Words());
            require(!limited.fullSubgroups && stats.localSize == std::array<std::uint32_t, 3>{128u, 1u, 1u}, "invocation-limited 4-wave mesh did not fall back to two-lane");
        }

        {
            const auto tight = ShaderRecompiler::Recompile(MakeRequest(code, 64u, 128u, 1024u, 200u, true, false));
            const auto stats = InspectModule(tight.spirv.Words());
            require(!tight.fullSubgroups && stats.localSize == std::array<std::uint32_t, 3>{32u, 1u, 1u}, "shared-memory-limited mesh did not fall back to two-lane");
        }

        {
            const auto divergent2 = ShaderRecompiler::Recompile(MakeRequest(divergentCode, 128u, 128u, 32768u, 0u, true, false));
            const auto stats = InspectModule(divergent2.spirv.Words());
            require(!divergent2.fullSubgroups && stats.localSize == std::array<std::uint32_t, 3>{64u, 1u, 1u}, "multi-wave divergent mesh did not fall back to two-lane");
        }

        for (const std::uint32_t waves : {1u, 2u}) {
            const std::uint32_t threads = waves * 64u;
            const auto anySize = ShaderRecompiler::Recompile(MakeRequest(code, threads, 128u, 32768u, 0u, true, true));
            const auto stats = InspectModule(anySize.spirv.Words());
            require(anySize.fullSubgroups && anySize.hostSubgroupSize == 0u, "spannedAnySubgroup mesh did not set hostSubgroupSize=0");
            require(stats.localSize == std::array<std::uint32_t, 3>{threads, 1u, 1u}, "spannedAnySubgroup LocalSize mismatch");
            require(stats.allInterfaceVarsListed, "spannedAnySubgroup missing interface variable: " + stats.missingVar);
        }

        {
            const auto ldsUniform = BuildMeshLdsShader(false);
            const auto ldsDivergent = BuildMeshLdsShader(true);
            for (const std::uint32_t waves : {1u, 2u}) {
                const std::uint32_t threads = waves * 64u;
                const auto spanned = ShaderRecompiler::Recompile(MakeRequest(ldsUniform, threads, 128u, 32768u, 128u, true, false));
                const auto stats = InspectModule(spanned.spirv.Words());
                require(spanned.fullSubgroups && stats.localSize == std::array<std::uint32_t, 3>{threads, 1u, 1u}, "uniform LDS mesh did not stay spanned");
                require(stats.ldsStoreBarrierLoad, "uniform LDS spanned mesh did not separate the LDS store and load with a workgroup barrier");
                require(stats.allInterfaceVarsListed, "uniform LDS spanned mesh missing interface variable: " + stats.missingVar);
                if (waves > 1u) {
                    const auto fallback = ShaderRecompiler::Recompile(MakeRequest(ldsDivergent, threads, 128u, 32768u, 128u, true, false));
                    const auto fallbackStats = InspectModule(fallback.spirv.Words());
                    require(!fallback.fullSubgroups && fallbackStats.localSize == std::array<std::uint32_t, 3>{threads / 2u, 1u, 1u}, "divergent LDS mesh did not fall back to two-lane");
                }
            }
        }

        {
            const auto reqOn = MakeRequest(code, 64u, 128u, 32768u, 0u, true, false);
            const auto reqOff = MakeRequest(code, 64u, 128u, 32768u, 0u, false, false);
            std::vector<std::uint64_t> keyOn;
            std::vector<std::uint64_t> keyOff;
            ShaderRecompiler::RecompileCacheKey::Build(reqOn, keyOn);
            ShaderRecompiler::RecompileCacheKey::Build(reqOff, keyOff);
            require(keyOn != keyOff, "CacheKey did not distinguish meshSpannedWaves");
        }

        std::cout << "mesh spanned wave tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
