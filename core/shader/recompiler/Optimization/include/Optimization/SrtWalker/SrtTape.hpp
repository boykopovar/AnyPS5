#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTTAPE_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTTAPE_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/SrtWalker.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace ShaderRecompiler::Detail {

class SrtTape {
public:
    static const SrtTape* For(const IrResourcePlan& plan);
    static bool Enabled();
    static bool Verified();

    bool Run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const;

    std::size_t Nodes() const { return nodes.size(); }

    bool RunFlat(const IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, bool conditionsEvaluable, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources, const SrtRuntime* sides = nullptr) const;
    bool HasFlat(const IrResourcePlan& plan) const;

private:
    template<typename TNode>
    friend class SrtTapeCompiler;
    static std::shared_ptr<const SrtTape> Compile(const IrResourcePlan& plan);
    enum class Op : std::uint8_t {
        Fail, Const, UserData, ShaderBase, Read, ReadConstBuffer, ExtractHalf, AddCarry, ConstructU64,
        ConvertF32U32, ConvertU32F32, ConvertS32F32, FPMul32, FPTrunc32, FPIsNan32, FPOrdLessThanEqual32, FPOrdGreaterThanEqual32, FPUnordLessThanEqual32, FPUnordGreaterThanEqual32, NanPropagateF32,
        IAdd32, IAdd64, ISub32, ISub64, IMul32, IMul64, SMin32, UMin32, SMax32, UMax32, BitwiseAnd32, BitwiseAnd64, BitwiseOr32, BitwiseXor32, BitwiseNot32, BitCount32, FindILsb32, FindUMsb32,
        ShiftLeftLogical32, ShiftLeftLogical64, ShiftRightLogical32, ShiftRightLogical64, ShiftRightArithmetic32, ShiftRightArithmetic64,
        BitFieldUExtract, BitFieldSExtract, BitFieldInsert, Select, IEqual32, INotEqual32, SLessThan32, ULessThan32, UGreaterThan32, UGreaterThanEqual32,
        LogicalAnd, LogicalOr, LogicalXor, LogicalNot
    };
    static constexpr std::uint32_t NoNode = 0xffffffffu;
    struct Node {
        Op op = Op::Fail;
        bool clean = false;
        bool loaded = false;
        std::uint8_t component = 0;
        std::uint8_t argumentCount = 0;
        std::int32_t baseWord = -1;
        std::array<std::uint32_t, 6> arguments{};
        std::uint64_t immediate = 0;
        const void* source = nullptr;
    };
    struct Frame;
    bool run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const;
    bool evaluate(Frame& frame, std::uint32_t index, std::uint64_t& result) const;
    bool compute(Frame& frame, const Node& node, std::uint64_t& result) const;
    static bool arithmetic(Op op, std::uint8_t component, const std::array<std::uint64_t, 6>& operand, std::uint64_t& result);

    struct FlatInst {
        Op op = Op::Fail;
        std::uint8_t component = 0;
        std::array<std::uint32_t, 6> arguments{};
        std::uint64_t immediate = 0;
        bool clean = false;
        bool loaded = false;
        bool baseOnly = false;
        std::int32_t origin = -1;
        std::int32_t leafSlot = -1;
    };
    void compileFlat(const IrResourcePlan& plan) const;
    mutable std::once_flag flatOnce;
    mutable bool flatReady = false;
    mutable std::vector<FlatInst> flatCode;
    mutable std::vector<std::uint32_t> flatSourceRegisters;
    mutable std::vector<std::uint32_t> flatSlotRegisters;
    mutable std::vector<std::uint32_t> flatConditionRegisters;

    std::vector<Node> nodes;
    std::vector<std::array<std::uint32_t, 8>> sourceDwords;
    std::vector<std::uint32_t> flatRoots;
    std::vector<std::uint32_t> conditionRoots;
};

}

#endif
