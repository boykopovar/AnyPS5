#ifndef CORE_SHADER_RECOMPILIER_CONTROLFLOW_INCLUDE_CONTROLFLOW_GRAPHBUILDER_HPP
#define CORE_SHADER_RECOMPILIER_CONTROLFLOW_INCLUDE_CONTROLFLOW_GRAPHBUILDER_HPP

#include "ControlFlow/ControlFlowGraph.hpp"
#include "RdnaDecoder/RdnaProgram.hpp"
#include "SplitStateAbi.hpp"
#include <bitset>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ShaderRecompiler {

struct UserDataTail {
    std::uint32_t programCounter;
    std::uint32_t userDataRegister;
    std::optional<std::uint32_t> constantHigh;
};

[[nodiscard]] std::optional<UserDataTail> FindUserDataTail(const RdnaProgram& program, std::uint32_t userDataBase, std::uint32_t userDataCount);
[[nodiscard]] std::vector<std::uint32_t> LinkUserDataTail(const RdnaProgram& program, const UserDataTail& tail, const RdnaProgram& continuation);

struct SwappcInfo {
    bool fetchCallAllowed = false;
    std::uint32_t userDataBaseRegister = 0;
    std::uint32_t userDataCount = 0;
    std::uint32_t waveSize = 0;
    std::span<const std::uint32_t> linkedCallFallbacks;
};

struct SwappcCall {
    std::uint32_t callIndex = 0;
    std::uint32_t linkRegister = 0;
    bool fetch = false;
    std::uint32_t targetIndex = 0;
    std::uint32_t targetProgramCounter = 0;
    std::uint32_t returnIndex = 0;
    std::uint32_t returnTargetProgramCounter = 0;
};

struct UserDataCall {
    std::uint32_t programCounter = 0;
    std::uint32_t linkRegister = 0;
    std::uint32_t userDataRegister = 0;
};

struct TableCall {
    std::uint32_t programCounter = 0;
    std::uint32_t linkRegister = 0;
    std::uint32_t targetRegister = 0;
    std::uint32_t userDataRegister = 0;
    std::uint32_t descriptorOffset = 0;
    std::uint32_t entryOffset = 0;
    std::uint32_t entryStride = 0;
    std::optional<std::uint64_t> constantPointer;
    std::uint32_t constantPointerLowProgramCounter = 0;
    std::uint32_t constantPointerHighProgramCounter = 0;
    bool descriptorInUserData = false;
    std::optional<std::uint32_t> nestedDescriptorOffset;
};

struct TableCallee {
    std::uint64_t target = 0;
    std::vector<std::uint32_t> code;
    std::optional<std::uint64_t> codeHash;
};

[[nodiscard]] std::optional<std::uint32_t> UnresolvableSwappcTarget(const RdnaProgram& program, const SwappcInfo* swappc);
[[nodiscard]] std::vector<UserDataCall> FindUserDataCalls(const RdnaProgram& program, const SwappcInfo& swappc);
[[nodiscard]] std::optional<std::uint32_t> UserDataCalleeLength(std::span<const std::uint32_t> callee, std::uint32_t linkRegister, bool allowGetpc = false);
[[nodiscard]] std::vector<std::uint32_t> LinkUserDataCalls(const RdnaProgram& program, std::span<const UserDataCall> calls, std::span<const std::vector<std::uint32_t>> callees);
[[nodiscard]] std::vector<TableCall> FindTableCalls(const RdnaProgram& program, const SwappcInfo& swappc);
struct TableCallSplit {
    std::uint32_t loopProgramCounter = 0;
    std::uint32_t callProgramCounter = 0;
    std::uint32_t exitProgramCounter = 0;
    std::vector<std::uint32_t> vectors;
    std::uint32_t waveSize = 64;
};

[[nodiscard]] std::optional<TableCallSplit> SplitTableCall(const RdnaProgram& program, const TableCall& call, std::span<const TableCallee> callees, std::uint32_t waveSize, std::string& refusal);

struct SplitTableCallProgram {
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> plan;
    bool shared = false;
};

struct SplitTableCallPrograms {
    SplitTableCallProgram entry;
    std::vector<std::shared_ptr<const SplitTableCallProgram>> callees;
    SplitTableCallProgram repeat;
    SplitTableCallProgram resume;
    std::uint32_t stateVectors = 0;
    bool continuation = false;
};

[[nodiscard]] SplitTableCallPrograms BuildSplitTableCallPrograms(const RdnaProgram& program, const TableCall& call, std::span<const TableCallee> callees, const TableCallSplit& split, std::uint32_t vectorCount);

struct TableCallContinuation {
    std::uint32_t headerProgramCounter = 0;
    std::uint32_t replayProgramCounter = 0;
    std::uint32_t callProgramCounter = 0;
    std::vector<std::uint32_t> registers;
    std::vector<std::uint32_t> assumed;
    std::vector<std::uint32_t> skipped;
    std::vector<std::uint32_t> guarded;
    std::vector<SplitStateAbi::LaneMask> lanes;
    std::vector<std::uint32_t> witnessed;
    std::vector<std::uint32_t> ended;
    std::uint32_t witnessRegister = SplitStateAbi::NoWitness;
    bool keepsMemory = false;
};

struct InstructionEffects {
    std::bitset<256> vectors;
    std::bitset<128> scalars;
    std::bitset<128> overwritten;
    bool runsOnce = false;
    bool losesResult = false;
};

[[nodiscard]] InstructionEffects EffectsAcrossRounds(const RdnaInstruction& instruction, std::uint32_t waveSize);
[[nodiscard]] std::optional<TableCallContinuation> ContinueTableCall(const RdnaProgram& program, const TableCall& call, std::span<const TableCallee> callees, std::uint32_t vectorCount, std::string& refusal, std::uint32_t waveSize = 0u, std::uint32_t subgroupSize = 32u);
[[nodiscard]] SplitTableCallPrograms BuildTableCallContinuation(const RdnaProgram& program, const TableCall& call, std::span<const TableCallee> callees, const TableCallContinuation& continuation);

struct TableCallContinuationFrame {
    TableCallContinuationFrame() = default;
    TableCallContinuationFrame(const TableCallContinuationFrame&) = delete;
    TableCallContinuationFrame& operator=(const TableCallContinuationFrame&) = delete;
    TableCallContinuationFrame(TableCallContinuationFrame&&) = default;
    TableCallContinuationFrame& operator=(TableCallContinuationFrame&&) = default;
    std::vector<std::uint32_t> programWords;
    std::vector<std::uint32_t> servedWords;
    RdnaProgram program;
    RdnaProgram served;
    TableCall call;
    TableCallContinuation continuation;
    SplitTableCallProgram entry;
    SplitTableCallProgram resume;
    std::uint32_t go = 0;
    std::uint32_t startStub = 0;
    std::uint32_t returnProgramCounter = 0;
    std::uint32_t slots = 0;
    std::vector<SplitStateAbi::Point> repeatedPoints;
};

[[nodiscard]] TableCallContinuationFrame PrepareTableCallContinuation(const RdnaProgram& program, const TableCall& call, const TableCallContinuation& continuation);
[[nodiscard]] SplitTableCallProgram BuildTableCallContinuationCallee(const TableCallContinuationFrame& frame, const TableCallee& callee);

struct MergedTableCalls {
    std::vector<std::uint32_t> code;
    TableCall call;
    std::uint32_t selector = 0;
};
[[nodiscard]] bool TableCallSitesMergeable(const RdnaProgram& program, std::span<const TableCall> calls, std::string& refusal);
[[nodiscard]] std::optional<MergedTableCalls> MergeTableCalls(const RdnaProgram& program, std::span<const TableCall> calls, std::span<const TableCallee> callees, bool wholeProgram, std::string& refusal);
[[nodiscard]] std::optional<std::vector<std::uint32_t>> RetargetTableCallPointer(std::span<const std::uint32_t> code, const RdnaProgram& program, const TableCall& call, std::uint64_t address);
struct LinkedCalls {
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> fallbacks;
};

[[nodiscard]] LinkedCalls LinkCalls(const RdnaProgram& program, std::span<const UserDataCall> userDataCalls, std::span<const std::vector<std::uint32_t>> userDataCallees,
    std::span<const TableCall> tableCalls, std::span<const std::vector<TableCallee>> tableCallees);

class GraphBuilder {
public:
    [[nodiscard]] ControlFlowGraph Build(const RdnaProgram& program, const SwappcInfo* swappc = nullptr) const;

private:
    [[nodiscard]] std::vector<BasicBlock> splitIntoBlocks(const RdnaProgram& program, const std::vector<SwappcCall>& calls) const;
    void linkBlocks(std::vector<BasicBlock>& blocks, const RdnaProgram& program, const std::vector<SwappcCall>& calls) const;
};

}

#endif
