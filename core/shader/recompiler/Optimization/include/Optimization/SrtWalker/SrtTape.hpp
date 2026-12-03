#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTTAPE_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTTAPE_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/SrtWalker.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace ShaderRecompiler::Detail {

struct SrtReplay {
    enum class Guard : std::uint8_t { None, Nonzero, WordNonzero, WordMax };
    enum class Refusal : std::uint8_t { Walk, Condition, Operand };

    struct Step {
        std::uint16_t node;
        std::uint8_t descriptorBytes = 0;
        bool nested = false;
        bool branch = false;
        Guard guard = Guard::None;
        bool expected = false;
        bool failed = false;

        bool operator==(const Step&) const = default;
    };

    bool valid = false;
    bool allowFailedSteps = false;
    bool hasFailedSteps = false;
    Refusal refusal = Refusal::Walk;
    std::vector<Step> steps;
    std::vector<std::array<std::uint32_t, 8>> sources;
    std::vector<DescriptorValue> descriptors;
    std::vector<std::uint32_t> flat;
    struct Program;
    std::shared_ptr<const Program> program;
    std::size_t flatCount = 0;

    std::size_t ReplayBytes() const;
};

class SrtTape {
public:
    static constexpr std::size_t ReplayNodeLimit = 2048;
    static const SrtTape* For(const IrResourcePlan& plan);
    static bool Enabled();
    static bool Verified();

    bool Run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const;

    enum class ReplayResult { Matched, Branch, Read, ImageDescriptor, SamplerDescriptor, ConditionChanged, MatchedImages };
    static ReplayResult RunReplay(const SrtReplay& replay, const SrtRuntime& runtime, std::span<DescriptorValue> buffers, std::size_t imageCount, std::span<std::uint32_t> flat, std::span<DescriptorValue> images = {});

    std::size_t Nodes() const { return nodes.size(); }

private:
    friend class SrtTapeCompiler;
    friend struct SrtReplay::Program;
    static std::shared_ptr<const SrtTape> Compile(const IrResourcePlan& plan);
    enum class Op : std::uint8_t {
        Fail, Const, UserData, ShaderBase, Read, ReadConstBuffer, ExtractHalf, AddCarry, ConstructU64,
        ConvertF32U32, ConvertU32F32, FPMul32, FPTrunc32, FPIsNan32, FPOrdLessThanEqual32, FPOrdGreaterThanEqual32, FPUnordLessThanEqual32, FPUnordGreaterThanEqual32,
        IAdd32, IAdd64, ISub32, ISub64, IMul32, IMul64, SMin32, UMin32, BitwiseAnd32, BitwiseAnd64, BitwiseOr32, BitwiseXor32, BitwiseNot32,
        ShiftLeftLogical32, ShiftLeftLogical64, ShiftRightLogical32, ShiftRightLogical64, ShiftRightArithmetic32, ShiftRightArithmetic64,
        BitFieldUExtract, BitFieldSExtract, BitFieldInsert, Select, IEqual32, INotEqual32, SLessThan32, ULessThan32, UGreaterThan32,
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
        std::array<std::uint32_t, 5> arguments{};
        std::uint64_t immediate = 0;
        const IrValue* source = nullptr;
    };
    struct Frame;
    bool evaluate(Frame& frame, std::uint32_t index, std::uint64_t& result) const;
    bool compute(Frame& frame, const Node& node, std::uint64_t& result) const;

    static bool applyOperation(Op op, unsigned component, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d, std::uint64_t& result);
    void compileReplay(SrtReplay& replay, const Frame& frame) const;

    std::uint64_t replayId = 0;
    std::vector<Node> nodes;
    std::vector<std::array<std::uint32_t, 8>> sourceDwords;
    std::vector<std::uint32_t> flatRoots;
    std::vector<std::uint32_t> conditionRoots;
    std::uint32_t readNodes = 0;
};

}

#endif
