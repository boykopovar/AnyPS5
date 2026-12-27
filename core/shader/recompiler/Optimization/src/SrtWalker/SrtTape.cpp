#include "Optimization/SrtWalker/SrtTape.hpp"
#include "Optimization/SrtWalker/SrtDescriptorEvaluation.hpp"
#include "Optimization/SrtWalker/SrtAddressArithmetic.hpp"
#include "Optimization/SrtWalker/SrtEvaluator.hpp"
#include "Optimization/SrtWalker/SrtFloatArithmetic.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "ThreadOwned.hpp"

#include <atomic>
#include <array>
#include <cstdio>
#include <functional>
#include <unordered_map>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <utility>

namespace ShaderRecompiler::Detail {

namespace {

float float32(std::uint64_t bits) { return std::bit_cast<float>(static_cast<std::uint32_t>(bits)); }

std::uint64_t float32Bits(float value) { return std::bit_cast<std::uint32_t>(value); }

constexpr std::uint32_t MainContext = 0;
constexpr std::uint32_t CleanContext = 1;
constexpr std::uint32_t MaxDepth = 512;

}

template<typename TNode>
class SrtTapeCompiler {
public:
    SrtTapeCompiler(const IrResourcePlan& plan, SrtTape& tape) : plan(plan), tape(tape) {
        contexts.push_back({TNode{}, false, true});
        contexts.push_back({TNode{}, true, false});
    }

    bool Build() {
        tape.sourceDwords.assign(plan.descriptorSources.size(), {});
        for (auto& dwords : tape.sourceDwords) dwords.fill(SrtTape::NoNode);
        for (const auto index : plan.materializationSources) {
            if (index >= plan.descriptorSources.size()) return false;
            const auto& source = plan.descriptorSources[index];
            if (source.dwordCount > source.dwords.size()) return false;
            for (std::uint32_t dword = 0; dword < source.dwordCount; ++dword) tape.sourceDwords[index][dword] = compile(TNode::SourceDword(plan, index, dword), MainContext, 0);
        }
        tape.flatRoots.resize(plan.srtReads.size());
        for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
            const auto& read = plan.srtReads[slot];
            const bool clean = read.flatOffset < plan.cleanFlatSlots.size() && plan.cleanFlatSlots[read.flatOffset] != 0u;
            tape.flatRoots[slot] = compile(TNode::SrtRead(plan, static_cast<std::uint32_t>(slot)), clean ? CleanContext : MainContext, 0);
        }
        tape.conditionRoots.assign(plan.controlFlow.size(), SrtTape::NoNode);
        for (std::size_t block = 0; block < plan.controlFlow.size(); ++block) {
            TNode condition;
            if (TNode::Condition(plan, static_cast<std::uint32_t>(block), condition)) tape.conditionRoots[block] = compile(condition, CleanContext, 0);
        }
        return !malformed;
    }

private:
    using Op = SrtTape::Op;
    using Node = SrtTape::Node;
    struct Context {
        TNode mask;
        bool clean;
        bool cleanSlots;
    };
    static constexpr std::uint32_t Building = 0xfffffffeu;

    std::uint32_t emit(const Node& node) {
        tape.nodes.push_back(node);
        return static_cast<std::uint32_t>(tape.nodes.size() - 1);
    }

    std::uint32_t fail() {
        if (failNode == SrtTape::NoNode) failNode = emit({});
        return failNode;
    }

    std::uint32_t malformedFail() {
        malformed = true;
        return fail();
    }

    std::uint32_t constant(std::uint64_t value) {
        Node node;
        node.op = Op::Const;
        node.immediate = value;
        return emit(node);
    }

    std::uint32_t compile(TNode value, std::uint32_t context, std::uint32_t depth) {
        if (!value.Valid() || depth > MaxDepth) return malformedFail();
        if (value.HasImmediate()) {
            const auto bits = value.ImmediateBits();
            switch (value.Type()) {
                case IrType::Bool: return constant(bits != 0u ? 1u : 0u);
                case IrType::U8: return constant(static_cast<std::uint8_t>(bits));
                case IrType::U16: return constant(static_cast<std::uint16_t>(bits));
                case IrType::U32: return constant(static_cast<std::uint32_t>(bits));
                case IrType::U64: return constant(bits);
                case IrType::F32: return constant(float32Bits(std::bit_cast<float>(static_cast<std::uint32_t>(bits))));
                default: return fail();
            }
        }
        if (value.Opcode() == IrOpcode::Void) return fail();
        const auto mask = contexts[context].mask;
        if (mask.Valid() && IsRuntimeSelect(value.Opcode()) && value.ArgumentCount() == 3 && ActiveMaskImplies(plan, mask, value.Argument(0))) return compile(value.Argument(1), context, depth + 1);
        const auto key = std::make_pair(value.Identity(), context);
        if (const auto found = built.find(key); found != built.end()) return found->second == Building ? fail() : found->second;
        built.emplace(key, Building);
        const auto index = build(value, context, depth);
        built[key] = index;
        return index;
    }

    std::uint32_t operation(Op op, const TNode& value, std::uint32_t context, std::uint32_t depth, std::uint8_t count) {
        if (value.ArgumentCount() < count) return malformedFail();
        Node node;
        node.op = op;
        node.argumentCount = count;
        for (std::uint8_t index = 0; index < count; ++index) node.arguments[index] = compile(value.Argument(index), context, depth + 1);
        return emit(node);
    }

    std::uint32_t build(const TNode& value, std::uint32_t context, std::uint32_t depth) {
        const auto current = contexts[context];
        switch (value.Opcode()) {
            case IrOpcode::GetUserData: {
                if (value.ArgumentCount() < 1 || !value.Argument(0).Valid()) return malformedFail();
                const auto reg = RegIndex(static_cast<ScalarReg>(value.Argument(0).RegisterIndex()));
                if (reg < plan.userDataBase) return fail();
                Node node;
                node.op = Op::UserData;
                node.immediate = reg - plan.userDataBase;
                return emit(node);
            }
            case IrOpcode::GetShaderBase: {
                Node node;
                node.op = Op::ShaderBase;
                return emit(node);
            }
            case IrOpcode::Phi: {
                TNode resolved;
                return ResolveInvariantPhiNode(plan, value, resolved) ? compile(resolved, context, depth + 1) : fail();
            }
            case IrOpcode::ReadFirstLane: {
                if (value.ArgumentCount() < 2) return malformedFail();
                const TNode laneMask = value.Argument(1);
                contexts.push_back({laneMask, current.clean, current.cleanSlots});
                return compile(value.Argument(0), static_cast<std::uint32_t>(contexts.size() - 1), depth + 1);
            }
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32:
                if (value.ArgumentCount() < 1) return malformedFail();
                return compile(value.Argument(0), context, depth + 1);
            case IrOpcode::CompositeExtractU64:
            case IrOpcode::CompositeExtractU32x2: {
                if (value.ArgumentCount() < 2) return malformedFail();
                const TNode index = value.Argument(1);
                if (!index.Valid() || !index.HasImmediate() || index.Type() != IrType::U32) return fail();
                const auto component = static_cast<std::uint32_t>(index.ImmediateBits());
                if (component >= 2u) return fail();
                if (value.Opcode() == IrOpcode::CompositeExtractU64) {
                    Node node;
                    node.op = Op::ExtractHalf;
                    node.component = static_cast<std::uint8_t>(component);
                    node.argumentCount = 1;
                    node.arguments[0] = compile(value.Argument(0), context, depth + 1);
                    return emit(node);
                }
                const TNode source = value.Argument(0);
                if (!source.Valid() || source.Opcode() == IrOpcode::Void) return fail();
                if (source.Opcode() == IrOpcode::CompositeConstructU32x2) {
                    if (source.ArgumentCount() <= component) return malformedFail();
                    return compile(source.Argument(component), context, depth + 1);
                }
                if (source.Opcode() == IrOpcode::IAddCarry32) {
                    if (source.ArgumentCount() < 2) return malformedFail();
                    Node node;
                    node.op = Op::AddCarry;
                    node.component = static_cast<std::uint8_t>(component);
                    node.argumentCount = 2;
                    node.arguments[0] = compile(source.Argument(0), context, depth + 1);
                    node.arguments[1] = compile(source.Argument(1), context, depth + 1);
                    return emit(node);
                }
                return fail();
            }
            case IrOpcode::CompositeExtractU32x4: {
                if (value.ArgumentCount() < 2) return malformedFail();
                const TNode index = value.Argument(1);
                const TNode source = value.Argument(0);
                if (!index.Valid() || !index.HasImmediate() || index.Type() != IrType::U32 || index.ImmediateBits() >= 4u) return fail();
                if (!source.Valid() || source.Opcode() != IrOpcode::CompositeConstructU32x4 || source.ArgumentCount() != 4u) return fail();
                return compile(source.Argument(static_cast<std::uint32_t>(index.ImmediateBits())), context, depth + 1);
            }
            case IrOpcode::CompositeConstructU64: return operation(Op::ConstructU64, value, context, depth, 2);
            case IrOpcode::ReadConst: {
                if (value.ArgumentCount() < 2) return malformedFail();
                const TNode slot = value.Argument(1);
                if (!slot.Valid() || !slot.HasImmediate() || slot.Type() != IrType::U32) return fail();
                const auto index = static_cast<std::uint32_t>(slot.ImmediateBits());
                if (index >= plan.srtReads.size()) return fail();
                const bool clean = current.cleanSlots && index < plan.cleanFlatSlots.size() && plan.cleanFlatSlots[index] != 0u;
                return compile(TNode::SrtRead(plan, index), clean ? CleanContext : context, depth + 1);
            }
            case IrOpcode::LoadAddressU32:
            case IrOpcode::ReadConstBuffer: {
                const auto memoryIndex = value.template Flags<MemoryFlags>().index;
                if (!IsRawRead(plan, value.Opcode(), memoryIndex)) return fail();
                if (value.ArgumentCount() < 2) return malformedFail();
                if (memoryIndex >= plan.memoryInfo.size()) return fail();
                const auto& memory = plan.memoryInfo[memoryIndex];
                const TNode handle = value.Argument(0);
                if (!handle.Valid() || handle.Opcode() == IrOpcode::Void) return fail();
                if (handle.ArgumentCount() < 2) return malformedFail();
                Node node;
                node.op = value.Opcode() == IrOpcode::ReadConstBuffer ? Op::ReadConstBuffer : Op::Read;
                node.clean = current.clean;
                node.loaded = LoadedFromMemoryNode(handle);
                node.source = value.Identity();
                if (const TNode low = handle.Argument(0); low.Valid()) {
                    if (!low.HasImmediate() && low.Opcode() == IrOpcode::GetUserData && low.ArgumentCount() >= 1 && low.Argument(0).Valid()) {
                        const auto reg = RegIndex(static_cast<ScalarReg>(low.Argument(0).RegisterIndex()));
                        if (reg >= plan.userDataBase && reg - plan.userDataBase < SrtUserDataUse::TrackedWords) node.baseWord = static_cast<std::int32_t>(reg - plan.userDataBase);
                    }
                }
                const auto immediate = static_cast<std::int64_t>(static_cast<std::int32_t>(memory.offset));
                node.immediate = static_cast<std::uint64_t>(immediate);
                node.arguments[0] = compile(handle.Argument(0), context, depth + 1);
                node.arguments[1] = compile(handle.Argument(1), context, depth + 1);
                node.arguments[2] = compile(value.Argument(1), context, depth + 1);
                node.argumentCount = 3;
                if (node.op == Op::ReadConstBuffer) {
                    if (handle.ArgumentCount() != 4u || immediate < 0) return fail();
                    node.arguments[3] = compile(handle.Argument(2), context, depth + 1);
                    node.arguments[4] = compile(handle.Argument(3), context, depth + 1);
                    node.argumentCount = 5;
                }
                return emit(node);
            }
            case IrOpcode::IAdd32: return operation(Op::IAdd32, value, context, depth, 2);
            case IrOpcode::IAdd64: return operation(Op::IAdd64, value, context, depth, 2);
            case IrOpcode::ISub32: return operation(Op::ISub32, value, context, depth, 2);
            case IrOpcode::ISub64: return operation(Op::ISub64, value, context, depth, 2);
            case IrOpcode::IMul32: return operation(Op::IMul32, value, context, depth, 2);
            case IrOpcode::IMul64: return operation(Op::IMul64, value, context, depth, 2);
            case IrOpcode::SMin32: return operation(Op::SMin32, value, context, depth, 2);
            case IrOpcode::UMin32: return operation(Op::UMin32, value, context, depth, 2);
            case IrOpcode::SMax32: return operation(Op::SMax32, value, context, depth, 2);
            case IrOpcode::UMax32: return operation(Op::UMax32, value, context, depth, 2);
            case IrOpcode::ConvertF32U32: return operation(Op::ConvertF32U32, value, context, depth, 1);
            case IrOpcode::ConvertU32F32: return operation(Op::ConvertU32F32, value, context, depth, 1);
            case IrOpcode::ConvertS32F32: return operation(Op::ConvertS32F32, value, context, depth, 1);
            case IrOpcode::FPMul32: return operation(Op::FPMul32, value, context, depth, 2);
            case IrOpcode::FPTrunc32: return operation(Op::FPTrunc32, value, context, depth, 1);
            case IrOpcode::FPIsNan32: return operation(Op::FPIsNan32, value, context, depth, 1);
            case IrOpcode::FPOrdLessThanEqual32: return operation(Op::FPOrdLessThanEqual32, value, context, depth, 2);
            case IrOpcode::FPOrdGreaterThanEqual32: return operation(Op::FPOrdGreaterThanEqual32, value, context, depth, 2);
            case IrOpcode::FPUnordLessThanEqual32: return operation(Op::FPUnordLessThanEqual32, value, context, depth, 2);
            case IrOpcode::FPUnordGreaterThanEqual32: return operation(Op::FPUnordGreaterThanEqual32, value, context, depth, 2);
            case IrOpcode::NanPropagateF32: return operation(Op::NanPropagateF32, value, context, depth, 6);
            case IrOpcode::BitwiseAnd32: return operation(Op::BitwiseAnd32, value, context, depth, 2);
            case IrOpcode::BitwiseAnd64: return operation(Op::BitwiseAnd64, value, context, depth, 2);
            case IrOpcode::BitwiseOr32: return operation(Op::BitwiseOr32, value, context, depth, 2);
            case IrOpcode::BitwiseXor32: return operation(Op::BitwiseXor32, value, context, depth, 2);
            case IrOpcode::BitwiseNot32: return operation(Op::BitwiseNot32, value, context, depth, 1);
            case IrOpcode::BitCount32: return operation(Op::BitCount32, value, context, depth, 1);
            case IrOpcode::FindILsb32: return operation(Op::FindILsb32, value, context, depth, 1);
            case IrOpcode::FindUMsb32: return operation(Op::FindUMsb32, value, context, depth, 1);
            case IrOpcode::ShiftLeftLogical32: return operation(Op::ShiftLeftLogical32, value, context, depth, 2);
            case IrOpcode::ShiftLeftLogical64: return operation(Op::ShiftLeftLogical64, value, context, depth, 2);
            case IrOpcode::ShiftRightLogical32: return operation(Op::ShiftRightLogical32, value, context, depth, 2);
            case IrOpcode::ShiftRightLogical64: return operation(Op::ShiftRightLogical64, value, context, depth, 2);
            case IrOpcode::ShiftRightArithmetic32: return operation(Op::ShiftRightArithmetic32, value, context, depth, 2);
            case IrOpcode::ShiftRightArithmetic64: return operation(Op::ShiftRightArithmetic64, value, context, depth, 2);
            case IrOpcode::BitFieldUExtract: return operation(Op::BitFieldUExtract, value, context, depth, 3);
            case IrOpcode::BitFieldSExtract: return operation(Op::BitFieldSExtract, value, context, depth, 3);
            case IrOpcode::BitFieldInsert: return operation(Op::BitFieldInsert, value, context, depth, 4);
            case IrOpcode::SelectU32:
            case IrOpcode::SelectU1:
            case IrOpcode::SelectF32: return operation(Op::Select, value, context, depth, 3);
            case IrOpcode::IEqual32: return operation(Op::IEqual32, value, context, depth, 2);
            case IrOpcode::INotEqual32: return operation(Op::INotEqual32, value, context, depth, 2);
            case IrOpcode::SLessThan32: return operation(Op::SLessThan32, value, context, depth, 2);
            case IrOpcode::ULessThan32: return operation(Op::ULessThan32, value, context, depth, 2);
            case IrOpcode::UGreaterThan32: return operation(Op::UGreaterThan32, value, context, depth, 2);
            case IrOpcode::UGreaterThanEqual32: return operation(Op::UGreaterThanEqual32, value, context, depth, 2);
            case IrOpcode::LogicalAnd: return operation(Op::LogicalAnd, value, context, depth, 2);
            case IrOpcode::LogicalOr: return operation(Op::LogicalOr, value, context, depth, 2);
            case IrOpcode::LogicalXor: return operation(Op::LogicalXor, value, context, depth, 2);
            case IrOpcode::LogicalNot: return operation(Op::LogicalNot, value, context, depth, 1);
            default: return fail();
        }
    }

    const IrResourcePlan& plan;
    SrtTape& tape;
    std::vector<Context> contexts;
    std::map<std::pair<const void*, std::uint32_t>, std::uint32_t> built;
    std::uint32_t failNode = SrtTape::NoNode;
    bool malformed = false;
};

bool SrtTape::Enabled() {
    static const bool enabled = std::getenv("APS5_NO_SRT_TAPE") == nullptr && std::getenv("APS5_SRT_DEBUG") == nullptr;
    return enabled;
}

bool SrtTape::Verified() {
    static const bool verified = std::getenv("APS5_VERIFY_SRT_TAPE") != nullptr;
    return verified;
}

std::shared_ptr<const SrtTape> SrtTape::Compile(const IrResourcePlan& plan) {
    if (!plan.srtPlanComplete) return nullptr;
    auto tape = std::make_shared<SrtTape>();
    if (!plan.compact.values.empty()) {
        SrtTapeCompiler<CompactNode> compiler(plan, *tape);
        if (!compiler.Build()) return nullptr;
        return tape;
    }
    SrtTapeCompiler<IrNode> compiler(plan, *tape);
    if (!compiler.Build()) return nullptr;
    return tape;
}

const SrtTape* SrtTape::For(const IrResourcePlan& plan) {
    auto* slot = plan.tapeSlot.get();
    if (slot == nullptr || !Enabled()) return nullptr;
    if (!slot->ready.load(std::memory_order_acquire)) {
        std::call_once(slot->once, [&] {
            try {
                slot->tape = Compile(plan);
            } catch (...) {
                slot->tape = nullptr;
            }
        });
        slot->ready.store(true, std::memory_order_release);
    }
    return static_cast<const SrtTape*>(slot->tape.get());
}

struct SrtTape::Frame {
    const SrtRuntime& runtime;
    std::uint64_t* values;
    std::uint8_t* states;
    bool nullRoot = false;
    std::uint32_t addressDepth = 0;
    std::size_t descriptorBytes = 0;
};

bool SrtTape::evaluate(Frame& frame, std::uint32_t index, std::uint64_t& result) const {
    const auto state = frame.states[index];
    if (state == 1) {
        result = frame.values[index];
        return true;
    }
    if (state == 2) return false;
    std::uint64_t value = 0;
    if (!compute(frame, nodes[index], value)) {
        frame.states[index] = 2;
        return false;
    }
    frame.states[index] = 1;
    frame.values[index] = value;
    result = value;
    return true;
}

bool SrtTape::compute(Frame& frame, const Node& node, std::uint64_t& result) const {
    if (node.op == Op::LogicalAnd || node.op == Op::LogicalOr) {
        const bool decisive = node.op == Op::LogicalOr;
        std::uint64_t first = 0;
        std::uint64_t second = 0;
        const bool firstEvaluated = evaluate(frame, node.arguments[0], first);
        if (firstEvaluated && (first != 0u) == decisive) {
            result = decisive ? 1u : 0u;
            return true;
        }
        const bool secondEvaluated = evaluate(frame, node.arguments[1], second);
        if (secondEvaluated && (second != 0u) == decisive) {
            result = decisive ? 1u : 0u;
            return true;
        }
        if (!firstEvaluated || !secondEvaluated) return false;
        result = decisive ? 0u : 1u;
        return true;
    }
    if (node.op == Op::ULessThan32 || node.op == Op::UGreaterThan32) {
        const bool greater = node.op == Op::UGreaterThan32;
        std::uint64_t first = 0;
        std::uint64_t second = 0;
        const bool firstEvaluated = evaluate(frame, node.arguments[0], first);
        if (firstEvaluated && static_cast<std::uint32_t>(first) == (greater ? 0u : 0xffffffffu)) {
            result = 0u;
            return true;
        }
        const bool secondEvaluated = evaluate(frame, node.arguments[1], second);
        if (secondEvaluated && static_cast<std::uint32_t>(second) == (greater ? 0xffffffffu : 0u)) {
            result = 0u;
            return true;
        }
        if (!firstEvaluated || !secondEvaluated) return false;
        const auto lhs = static_cast<std::uint32_t>(greater ? second : first);
        const auto rhs = static_cast<std::uint32_t>(greater ? first : second);
        result = lhs < rhs ? 1u : 0u;
        return true;
    }
    std::array<std::uint64_t, 6> operand{};
    std::int32_t origin = -1;
    const bool addressCone = node.op == Op::Read || node.op == Op::ReadConstBuffer;
    for (std::uint8_t index = 0; index < node.argumentCount; ++index) {
        if (index == 0 && node.baseWord >= 0 && frame.runtime.userDataUse != nullptr && static_cast<std::size_t>(node.baseWord) < frame.runtime.userData.size()) {
            origin = node.baseWord;
            operand[0] = frame.runtime.userData[static_cast<std::size_t>(origin)];
            frame.runtime.userDataUse->asBase |= std::uint64_t {1} << origin;
            continue;
        }
        const bool nestedAddress = addressCone || (node.op == Op::Select && index == 0u);
        if (nestedAddress) ++frame.addressDepth;
        const bool ok = evaluate(frame, node.arguments[index], operand[index]);
        if (nestedAddress) --frame.addressDepth;
        if (!ok) return false;
    }
    const auto a = operand[0];
    const auto b = operand[1];
    const auto c = operand[2];
    const auto d = operand[3];
    switch (node.op) {
        case Op::Fail: return false;
        case Op::Const: result = node.immediate; return true;
        case Op::UserData:
            if (node.immediate >= frame.runtime.userData.size()) return false;
            if (frame.runtime.userDataUse != nullptr) frame.runtime.userDataUse->asValue |= node.immediate < SrtUserDataUse::TrackedWords ? std::uint64_t {1} << node.immediate : ~std::uint64_t {0};
            result = frame.runtime.userData[static_cast<std::size_t>(node.immediate)];
            return true;
        case Op::ShaderBase: result = frame.runtime.shaderBase; return true;
        case Op::Read:
        case Op::ReadConstBuffer: {
            const auto base = node.op == Op::ReadConstBuffer ? ConstBufferBase(a, b) : ((b << 32u) | static_cast<std::uint32_t>(a)) & AddressMask;
            const auto immediate = static_cast<std::int64_t>(node.immediate);
            std::uint64_t address = 0;
            if (node.op == Op::ReadConstBuffer) {
                const auto records = d;
                const auto byteOffset = static_cast<std::uint64_t>(immediate) + static_cast<std::uint32_t>(c);
                const auto aligned = byteOffset & ~std::uint64_t {3};
                const auto stride = (static_cast<std::uint32_t>(b) >> 16u) & 0x3fffu;
                const auto size = stride == 0u ? static_cast<std::uint64_t>(static_cast<std::uint32_t>(records)) : static_cast<std::uint64_t>(stride) * static_cast<std::uint32_t>(records);
                if (aligned > size || size - aligned < sizeof(std::uint32_t)) {
                    result = 0;
                    return true;
                }
                address = ((base & ~std::uint64_t {3}) + byteOffset) & ~std::uint64_t {3};
            } else {
                const auto relative = (immediate & ~std::int64_t {3}) + static_cast<std::int64_t>(static_cast<std::uint32_t>(c) & ~3u);
                if (!AddSignedAddress(base & ~std::uint64_t {3}, relative, address)) return false;
            }
            if (base == 0u && !node.loaded) {
                frame.nullRoot = true;
                return false;
            }
            if (frame.runtime.userDataUse != nullptr) frame.runtime.userDataUse->reads.emplace_back(address, origin);
            if (node.loaded && frame.runtime.accessible != nullptr && !frame.runtime.accessible(frame.runtime.userContext, address, sizeof(std::uint32_t))) return false;
            if (auto* trace = frame.runtime.readTrace; trace != nullptr) {
                if (node.source == trace->leaf) trace->leaves.emplace_back(trace->leafSlot, address);
                else trace->otherReads.push_back(address);
            }
            const auto reader = node.clean ? frame.runtime.readSpecializationMemory : frame.runtime.readMemory;
            std::uint32_t word = 0;
            if (reader != nullptr) {
                const bool scoped = frame.addressDepth == 0u && frame.descriptorBytes != 0u && frame.runtime.descriptorScope != nullptr;
                if (scoped) static_cast<void>(frame.runtime.descriptorScope(frame.runtime.userContext, frame.descriptorBytes));
                const bool ok = reader(frame.runtime.userContext, address, &word);
                if (scoped) static_cast<void>(frame.runtime.descriptorScope(frame.runtime.userContext, 0u));
                if (!ok) return false;
            } else {
                std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof(word));
            }
            result = word;
            return true;
        }
        case Op::ExtractHalf: result = static_cast<std::uint32_t>(a >> (node.component * 32u)); return true;
        case Op::AddCarry: {
            const auto sum = static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) + static_cast<std::uint32_t>(b);
            result = node.component == 0u ? static_cast<std::uint32_t>(sum) : static_cast<std::uint32_t>(sum >> 32u);
            return true;
        }
        case Op::ConstructU64: result = static_cast<std::uint32_t>(a) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(b)) << 32u); return true;
        case Op::ConvertF32U32: result = float32Bits(static_cast<float>(static_cast<std::uint32_t>(a))); return true;
        case Op::ConvertU32F32: {
            const auto value = float32(a);
            if (!std::isfinite(value) || value < 0.0f || static_cast<double>(value) > 4294967295.0) return false;
            result = static_cast<std::uint32_t>(value);
            return true;
        }
        case Op::ConvertS32F32: {
            const auto value = float32(a);
            if (!std::isfinite(value) || value < -2147483648.0f || value > 2147483520.0f) return false;
            result = static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
            return true;
        }
        case Op::FPMul32: result = float32Bits(float32(a) * float32(b)); return true;
        case Op::FPTrunc32: result = float32Bits(std::trunc(float32(a))); return true;
        case Op::FPIsNan32: result = std::isnan(float32(a)) ? 1u : 0u; return true;
        case Op::FPOrdLessThanEqual32: result = float32(a) <= float32(b) ? 1u : 0u; return true;
        case Op::FPOrdGreaterThanEqual32: result = float32(a) >= float32(b) ? 1u : 0u; return true;
        case Op::FPUnordLessThanEqual32: result = !(float32(a) > float32(b)) ? 1u : 0u; return true;
        case Op::FPUnordGreaterThanEqual32: result = !(float32(a) < float32(b)) ? 1u : 0u; return true;
        case Op::NanPropagateF32: result = PropagateNanF32(operand); return true;
        case Op::IAdd32: result = static_cast<std::uint32_t>(a + b); return true;
        case Op::IAdd64: result = a + b; return true;
        case Op::ISub32: result = static_cast<std::uint32_t>(a - b); return true;
        case Op::ISub64: result = a - b; return true;
        case Op::IMul32: result = static_cast<std::uint32_t>(a * b); return true;
        case Op::IMul64: result = a * b; return true;
        case Op::SMin32: result = static_cast<std::uint32_t>(std::min(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)), std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(b)))); return true;
        case Op::UMin32: result = std::min(static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b)); return true;
        case Op::SMax32: result = static_cast<std::uint32_t>(std::max(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)), std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(b)))); return true;
        case Op::UMax32: result = std::max(static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b)); return true;
        case Op::BitwiseAnd32: result = static_cast<std::uint32_t>(a & b); return true;
        case Op::BitwiseAnd64: result = a & b; return true;
        case Op::BitwiseOr32: result = static_cast<std::uint32_t>(a | b); return true;
        case Op::BitwiseXor32: result = static_cast<std::uint32_t>(a ^ b); return true;
        case Op::BitwiseNot32: result = ~static_cast<std::uint32_t>(a); return true;
        case Op::BitCount32: result = static_cast<std::uint32_t>(std::popcount(static_cast<std::uint32_t>(a))); return true;
        case Op::FindILsb32: result = static_cast<std::uint32_t>(a) == 0u ? 0xffffffffu : static_cast<std::uint32_t>(std::countr_zero(static_cast<std::uint32_t>(a))); return true;
        case Op::FindUMsb32: result = static_cast<std::uint32_t>(a) == 0u ? 0xffffffffu : static_cast<std::uint32_t>(31 - std::countl_zero(static_cast<std::uint32_t>(a))); return true;
        case Op::ShiftLeftLogical32: result = static_cast<std::uint32_t>(a) << (b & 31u); return true;
        case Op::ShiftLeftLogical64: result = a << (b & 63u); return true;
        case Op::ShiftRightLogical32: result = static_cast<std::uint32_t>(a) >> (b & 31u); return true;
        case Op::ShiftRightLogical64: result = a >> (b & 63u); return true;
        case Op::ShiftRightArithmetic32: result = static_cast<std::uint32_t>(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)) >> (b & 31u)); return true;
        case Op::ShiftRightArithmetic64: result = static_cast<std::uint64_t>(std::bit_cast<std::int64_t>(a) >> (b & 63u)); return true;
        case Op::BitFieldUExtract: {
            const auto offset = static_cast<std::uint32_t>(b);
            const auto width = static_cast<std::uint32_t>(c);
            if (offset > 32u || width > 32u - offset) return false;
            const auto mask = width == 32u ? 0xffffffffu : width == 0u ? 0u : (std::uint32_t {1} << width) - 1u;
            result = width == 0u ? 0u : (static_cast<std::uint32_t>(a) >> offset) & mask;
            return true;
        }
        case Op::BitFieldSExtract: {
            const auto offset = static_cast<std::uint32_t>(b);
            const auto width = static_cast<std::uint32_t>(c);
            if (offset > 32u || width > 32u - offset) return false;
            if (width == 0u) {
                result = 0;
                return true;
            }
            const auto mask = width == 32u ? 0xffffffffu : (std::uint32_t {1} << width) - 1u;
            auto bits = (static_cast<std::uint32_t>(a) >> offset) & mask;
            if (width < 32u && (bits & (std::uint32_t {1} << (width - 1u))) != 0u) bits |= ~mask;
            result = bits;
            return true;
        }
        case Op::BitFieldInsert: {
            const auto offset = static_cast<std::uint32_t>(c);
            const auto width = static_cast<std::uint32_t>(d);
            if (offset > 32u || width > 32u - offset) return false;
            if (width == 0u) {
                result = static_cast<std::uint32_t>(a);
                return true;
            }
            const auto mask = width == 32u ? 0xffffffffu : ((std::uint32_t {1} << width) - 1u) << offset;
            result = (static_cast<std::uint32_t>(a) & ~mask) | ((static_cast<std::uint32_t>(b) << offset) & mask);
            return true;
        }
        case Op::Select: result = a != 0u ? b : c; return true;
        case Op::IEqual32: result = static_cast<std::uint32_t>(a) == static_cast<std::uint32_t>(b) ? 1u : 0u; return true;
        case Op::INotEqual32: result = static_cast<std::uint32_t>(a) != static_cast<std::uint32_t>(b) ? 1u : 0u; return true;
        case Op::SLessThan32: result = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)) < std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(b)) ? 1u : 0u; return true;
        case Op::UGreaterThanEqual32: result = static_cast<std::uint32_t>(a) >= static_cast<std::uint32_t>(b) ? 1u : 0u; return true;
        case Op::ULessThan32:
        case Op::UGreaterThan32: return false;
        case Op::LogicalAnd:
        case Op::LogicalOr: return false;
        case Op::LogicalXor: result = (a != 0u) != (b != 0u) ? 1u : 0u; return true;
        case Op::LogicalNot: result = a == 0u ? 1u : 0u; return true;
    }
    return false;
}


void SrtTape::compileFlat(const IrResourcePlan& plan) const {
    std::vector<std::uint32_t> registerOf(nodes.size(), NoNode);
    std::unordered_map<const void*, std::uint32_t> leafSlots;
    const bool compact = !plan.compact.values.empty();
    for (std::uint32_t slot = 0; slot < plan.srtReads.size(); ++slot) {
        const auto& read = plan.srtReads[slot];
        if (read.value == nullptr || read.flatOffset >= plan.pureFlatSlots.size() || plan.pureFlatSlots[read.flatOffset] == 0u) continue;
        const void* identity = compact ? (slot < plan.compact.srtReads.size() ? CompactNode::SrtRead(plan, slot).Identity() : nullptr) : IrNode::SrtRead(plan, slot).Identity();
        if (identity != nullptr) leafSlots.emplace(identity, read.flatOffset);
    }
    std::vector<FlatInst> code;
    bool ok = true;
    const auto supported = [](Op op) {
        switch (op) {
            case Op::Fail: case Op::Const: case Op::UserData: case Op::ShaderBase: case Op::Read: case Op::ReadConstBuffer: case Op::ExtractHalf: case Op::AddCarry: case Op::ConstructU64:
            case Op::IAdd32: case Op::IAdd64: case Op::ISub32: case Op::ISub64: case Op::IMul32: case Op::BitwiseAnd32: case Op::BitwiseAnd64: case Op::BitwiseOr32:
            case Op::ShiftLeftLogical32: case Op::ShiftLeftLogical64: case Op::ShiftRightLogical32: case Op::ShiftRightLogical64: case Op::Select: case Op::IEqual32: case Op::INotEqual32: case Op::LogicalNot: case Op::LogicalAnd: case Op::LogicalOr: case Op::LogicalXor: case Op::ULessThan32: case Op::UGreaterThan32: case Op::SLessThan32:
                return true;
            default: return false;
        }
    };
    std::function<std::uint32_t(std::uint32_t)> emit = [&](std::uint32_t index) -> std::uint32_t {
        if (!ok || index >= nodes.size()) {
            ok = false;
            return 0u;
        }
        if (registerOf[index] != NoNode) return registerOf[index];
        const auto& node = nodes[index];
        if (!supported(node.op) || node.argumentCount > 5u) {
            ok = false;
            return 0u;
        }
        FlatInst inst;
        inst.op = node.op;
        inst.component = node.component;
        inst.immediate = node.immediate;
        inst.clean = node.clean;
        inst.loaded = node.loaded;
        if (node.source != nullptr) {
            const auto leaf = leafSlots.find(node.source);
            if (leaf != leafSlots.end()) inst.leafSlot = static_cast<std::int32_t>(leaf->second);
        }
        inst.arguments.fill(NoNode);
        for (std::uint8_t argument = 0; argument < node.argumentCount; ++argument) {
            if (argument == 0 && node.baseWord >= 0) {
                inst.origin = node.baseWord;
                FlatInst word;
                word.op = Op::UserData;
                word.baseOnly = true;
                word.immediate = static_cast<std::uint64_t>(node.baseWord);
                word.arguments.fill(NoNode);
                code.push_back(word);
                inst.arguments[0] = static_cast<std::uint32_t>(code.size() - 1u);
                continue;
            }
            inst.arguments[argument] = emit(node.arguments[argument]);
        }
        if (!ok) return 0u;
        code.push_back(inst);
        registerOf[index] = static_cast<std::uint32_t>(code.size() - 1u);
        return registerOf[index];
    };
    std::vector<std::uint32_t> sources;
    for (const auto sourceIndex : plan.materializationSources) {
        if (sourceIndex >= plan.descriptorSources.size() || sourceIndex >= sourceDwords.size()) return;
        for (std::uint32_t dword = 0; dword < plan.descriptorSources[sourceIndex].dwordCount; ++dword) sources.push_back(emit(sourceDwords[sourceIndex][dword]));
    }
    std::vector<std::uint32_t> slots;
    for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
        if (slot >= flatRoots.size()) return;
        slots.push_back(emit(flatRoots[slot]));
    }
    std::vector<std::uint32_t> conditions(plan.controlFlow.size(), NoNode);
    for (std::size_t block = 0; block < plan.controlFlow.size(); ++block) {
        if (block < conditionRoots.size() && conditionRoots[block] != NoNode) conditions[block] = emit(conditionRoots[block]);
    }
    if (!ok) return;
    flatCode = std::move(code);
    flatSourceRegisters = std::move(sources);
    flatSlotRegisters = std::move(slots);
    flatConditionRegisters = std::move(conditions);
    flatReady = true;
}

bool SrtTape::HasFlat(const IrResourcePlan& plan) const {
    std::call_once(flatOnce, [&] { compileFlat(plan); });
    return flatReady;
}

bool SrtTape::RunFlat(const IrResourcePlan& plan, std::span<const std::uint32_t> userData, std::uint64_t shaderBase, bool conditionsEvaluable, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources, const SrtRuntime* sides) const {
    auto* use = sides != nullptr ? sides->userDataUse : nullptr;
    auto* trace = sides != nullptr ? sides->readTrace : nullptr;
    if (!HasFlat(plan)) {
        return false;
    }
    constexpr std::size_t Inline = 1024;
    std::array<std::uint64_t, Inline> inlineRegisters;
    std::array<std::uint8_t, Inline> inlinePoison;
    std::vector<std::uint64_t> heapRegisters;
    std::vector<std::uint8_t> heapPoison;
    std::uint64_t* r = inlineRegisters.data();
    std::uint8_t* poison = inlinePoison.data();
    if (flatCode.size() > Inline) {
        heapRegisters.resize(flatCode.size());
        heapPoison.resize(flatCode.size());
        r = heapRegisters.data();
        poison = heapPoison.data();
    }
    for (std::size_t index = 0; index < flatCode.size(); ++index) {
        const auto& inst = flatCode[index];
        std::uint8_t bad = 0;
        std::array<std::uint64_t, 4> operand{};
        for (std::size_t argument = 0; argument < 4; ++argument) {
            const auto from = inst.arguments[argument];
            if (from < index) {
                operand[argument] = r[from];
                bad |= poison[from];
            }
        }
        const auto a = operand[0];
        const auto b = operand[1];
        const auto c = operand[2];
        const auto d = operand[3];
        std::uint64_t result = 0;
        switch (inst.op) {
            case Op::Fail: bad = 1; break;
            case Op::Const: result = inst.immediate; break;
            case Op::UserData:
                if (inst.immediate >= userData.size()) bad = 1;
                else result = userData[static_cast<std::size_t>(inst.immediate)];
                if (use != nullptr && !inst.baseOnly && !bad) use->asValue |= inst.immediate < SrtUserDataUse::TrackedWords ? std::uint64_t {1} << inst.immediate : ~std::uint64_t {0};
                if (use != nullptr && inst.baseOnly && !bad && inst.immediate < SrtUserDataUse::TrackedWords) use->asBase |= std::uint64_t {1} << inst.immediate;
                break;
            case Op::ShaderBase: result = shaderBase; break;
            case Op::Read:
            case Op::ReadConstBuffer: {
                if (bad) break;
                const auto base = inst.op == Op::ReadConstBuffer ? ConstBufferBase(a, b) : ((b << 32u) | static_cast<std::uint32_t>(a)) & AddressMask;
                const auto immediate = static_cast<std::int64_t>(inst.immediate);
                std::uint64_t address = 0;
                if (inst.op == Op::ReadConstBuffer) {
                    const auto byteOffset = static_cast<std::uint64_t>(immediate) + static_cast<std::uint32_t>(c);
                    const auto aligned = byteOffset & ~std::uint64_t {3};
                    const auto stride = (static_cast<std::uint32_t>(b) >> 16u) & 0x3fffu;
                    const auto size = stride == 0u ? static_cast<std::uint64_t>(static_cast<std::uint32_t>(d)) : static_cast<std::uint64_t>(stride) * static_cast<std::uint32_t>(d);
                    if (aligned > size || size - aligned < sizeof(std::uint32_t)) break;
                    address = ((base & ~std::uint64_t {3}) + byteOffset) & ~std::uint64_t {3};
                } else {
                    const auto relative = (immediate & ~std::int64_t {3}) + static_cast<std::int64_t>(static_cast<std::uint32_t>(c) & ~3u);
                    if (!AddSignedAddress(base & ~std::uint64_t {3}, relative, address)) {
                        bad = 1;
                        break;
                    }
                }
                if (base == 0u || address < 0x10000u) {
                    bad = 1;
                    break;
                }
                if (sides == nullptr || sides->accessible == nullptr || !sides->accessible(sides->userContext, address, sizeof(std::uint32_t))) {
                    bad = 1;
                    break;
                }
                if (use != nullptr) use->reads.emplace_back(address, inst.origin);
                if (trace != nullptr) {
                    if (inst.leafSlot >= 0) trace->leaves.emplace_back(static_cast<std::uint32_t>(inst.leafSlot), address);
                    else trace->otherReads.push_back(address);
                }
                std::uint32_t word = 0;
                if (inst.clean && sides != nullptr && sides->readSpecializationMemory != nullptr) {
                    if (!sides->readSpecializationMemory(sides->userContext, address, &word)) {
                        bad = 1;
                        break;
                    }
                } else {
                    std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof(word));
                }
                result = word;
                break;
            }
            case Op::ExtractHalf: result = static_cast<std::uint32_t>(a >> (inst.component * 32u)); break;
            case Op::AddCarry: {
                const auto sum = static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) + static_cast<std::uint32_t>(b);
                result = inst.component == 0u ? static_cast<std::uint32_t>(sum) : static_cast<std::uint32_t>(sum >> 32u);
                break;
            }
            case Op::ConstructU64: result = static_cast<std::uint32_t>(a) | (static_cast<std::uint64_t>(static_cast<std::uint32_t>(b)) << 32u); break;
            case Op::IAdd32: result = static_cast<std::uint32_t>(a + b); break;
            case Op::IAdd64: result = a + b; break;
            case Op::ISub32: result = static_cast<std::uint32_t>(a - b); break;
            case Op::ISub64: result = a - b; break;
            case Op::IMul32: result = static_cast<std::uint32_t>(a * b); break;
            case Op::BitwiseAnd32: result = static_cast<std::uint32_t>(a & b); break;
            case Op::BitwiseAnd64: result = a & b; break;
            case Op::BitwiseOr32: result = static_cast<std::uint32_t>(a | b); break;
            case Op::ShiftLeftLogical32: result = static_cast<std::uint32_t>(a) << (b & 31u); break;
            case Op::ShiftLeftLogical64: result = a << (b & 63u); break;
            case Op::ShiftRightLogical32: result = static_cast<std::uint32_t>(a) >> (b & 31u); break;
            case Op::ShiftRightLogical64: result = a >> (b & 63u); break;
            case Op::Select: {
                const auto chosen = a != 0u ? 1u : 2u;
                result = a != 0u ? b : c;
                bad = poison[inst.arguments[0]];
                if (!bad && inst.arguments[chosen] < index) bad = poison[inst.arguments[chosen]];
                break;
            }
            case Op::IEqual32: result = static_cast<std::uint32_t>(a) == static_cast<std::uint32_t>(b) ? 1u : 0u; break;
            case Op::INotEqual32: result = static_cast<std::uint32_t>(a) != static_cast<std::uint32_t>(b) ? 1u : 0u; break;
            case Op::LogicalNot: result = a == 0u ? 1u : 0u; break;
            case Op::LogicalXor: result = (a != 0u) != (b != 0u) ? 1u : 0u; break;
            case Op::LogicalAnd:
            case Op::LogicalOr: {
                const bool decisive = inst.op == Op::LogicalOr;
                const bool firstBad = inst.arguments[0] < index && poison[inst.arguments[0]];
                const bool secondBad = inst.arguments[1] < index && poison[inst.arguments[1]];
                if (!firstBad && (a != 0u) == decisive) bad = 0, result = decisive ? 1u : 0u;
                else if (!secondBad && (b != 0u) == decisive) bad = 0, result = decisive ? 1u : 0u;
                else result = decisive ? 0u : 1u;
                break;
            }
            case Op::ULessThan32: result = static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b) ? 1u : 0u; break;
            case Op::UGreaterThan32: result = static_cast<std::uint32_t>(a) > static_cast<std::uint32_t>(b) ? 1u : 0u; break;
            case Op::SLessThan32: result = std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)) < std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(b)) ? 1u : 0u; break;
            default: return false;
        }
        r[index] = result;
        poison[index] = bad;
    }
    const auto imageBase = plan.descriptorSources.size();
    auto& active = activeSources;
    active.assign(imageBase + plan.info.images.size(), 1u);
    thread_local std::vector<std::uint8_t>* activeFlatSlot = nullptr;
    auto& activeFlat = ShaderRecompiler::ThreadOwned(activeFlatSlot);
    activeFlat.assign(plan.srtReads.size(), 1u);
    thread_local std::vector<std::uint8_t>* visitedSlot = nullptr;
    auto& visited = ShaderRecompiler::ThreadOwned(visitedSlot);
    thread_local std::vector<std::uint32_t>* pendingSlot = nullptr;
    auto& pending = ShaderRecompiler::ThreadOwned(pendingSlot);
    if (!plan.controlFlow.empty()) {
        for (const auto& block : plan.controlFlow) {
            for (const auto source : block.sources) {
                if (source >= active.size()) return false;
                active[source] = 0u;
            }
            for (const auto image : block.images) {
                if (image >= plan.info.images.size()) return false;
                active[imageBase + image] = 0u;
            }
            for (const auto slot : block.flatSlots) {
                if (slot >= activeFlat.size()) return false;
                activeFlat[slot] = 0u;
            }
        }
        visited.assign(plan.controlFlow.size(), 0u);
        pending.assign(1, 0u);
        while (!pending.empty()) {
            const auto index = pending.back();
            pending.pop_back();
            if (index >= visited.size()) return false;
            if (visited[index]) continue;
            visited[index] = 1u;
            const auto& block = plan.controlFlow[index];
            for (const auto source : block.sources) active[source] = 1u;
            for (const auto image : block.images) active[imageBase + image] = 1u;
            for (const auto slot : block.flatSlots) activeFlat[slot] = 1u;
            const auto condition = flatConditionRegisters[index];
            if (conditionsEvaluable && condition != NoNode) {
                if (poison[condition]) {
                    return false;
                }
                if (block.successors.size() < 2) return false;
                pending.push_back(block.successors[static_cast<std::uint32_t>(r[condition]) != 0u ? 0u : 1u]);
            } else {
                pending.insert(pending.end(), block.successors.begin(), block.successors.end());
            }
        }
        if (!ApplySourceBlockGuards(plan, visited, active)) return false;
    }
    results.clear();
    std::size_t next = 0;
    for (const auto sourceIndex : plan.materializationSources) {
        DescriptorValue value;
        value.dwordCount = plan.descriptorSources[sourceIndex].dwordCount;
        for (std::uint32_t dword = 0; dword < value.dwordCount; ++dword) {
            const auto reg = flatSourceRegisters[next++];
            if (!active[sourceIndex]) continue;
            if (poison[reg]) {
                return false;
            }
            value.dwords[dword] = static_cast<std::uint32_t>(r[reg]);
        }
        results.push_back(value);
    }
    flat.assign(plan.srtReads.size(), 0u);
    for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
        const auto offset = plan.srtReads[slot].flatOffset;
        if (offset >= flat.size() || activeFlat[offset] == 0u) continue;
        const auto reg = flatSlotRegisters[slot];
        if (poison[reg]) {
            return false;
        }
        flat[offset] = static_cast<std::uint32_t>(r[reg]);
    }
    return true;
}

bool SrtTape::Run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const {
    return run(plan, runtime, results, flat, activeSources);
}

bool SrtTape::run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const {
    if (!plan.srtPlanComplete) return false;
    if (std::any_of(plan.cleanFlatSlots.begin(), plan.cleanFlatSlots.end(), [](std::uint8_t clean) { return clean != 0u; }) && runtime.readSpecializationMemory == nullptr) return false;
    auto* trace = runtime.readTrace;
    const auto leavesBefore = trace != nullptr ? trace->leaves.size() : 0;
    const auto readsBefore = trace != nullptr ? trace->otherReads.size() : 0;
    auto* use = runtime.userDataUse;
    const auto baseBefore = use != nullptr ? use->asBase : 0;
    const auto valueBefore = use != nullptr ? use->asValue : 0;
    const auto useReadsBefore = use != nullptr ? use->reads.size() : 0;
    const auto refuse = [&] {
        if (trace != nullptr) {
            trace->leaves.resize(leavesBefore);
            trace->otherReads.resize(readsBefore);
            trace->leaf = nullptr;
        }
        if (use != nullptr) {
            use->asBase = baseBefore;
            use->asValue = valueBefore;
            use->reads.resize(useReadsBefore);
        }
        return false;
    };
    constexpr std::size_t InlineNodes = 512;
    std::array<std::uint64_t, InlineNodes> inlineValues;
    std::array<std::uint8_t, InlineNodes> inlineStates;
    std::vector<std::uint64_t> heapValues;
    std::vector<std::uint8_t> heapStates;
    std::uint64_t* values = inlineValues.data();
    std::uint8_t* states = inlineStates.data();
    if (nodes.size() > InlineNodes) {
        heapValues.resize(nodes.size());
        heapStates.assign(nodes.size(), 0u);
        values = heapValues.data();
        states = heapStates.data();
    } else {
        std::fill_n(states, nodes.size(), std::uint8_t {0});
    }
    Frame frame {runtime, values, states};

    struct Scratch {
        std::uint32_t attempt = 0;
        std::vector<std::uint8_t> active;
        std::vector<std::uint8_t> activeFlat;
        std::vector<std::uint8_t> visited;
        std::vector<std::uint32_t> pending;
        std::vector<DescriptorValue> evaluated;
        std::vector<std::uint32_t> flattened;
    };
    struct ScratchStorage {};
    auto& scratch = HostThreadLocal<Scratch, ScratchStorage>();
    struct AttemptScope {
        std::uint32_t& depth;
        ~AttemptScope() { --depth; }
    } attemptScope{scratch.attempt};
    const auto attempt = scratch.attempt++;
    const SrtForceSyncScope forceSync(runtime, attempt == 2u);
    const auto invalidationsBefore = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
    auto& active = scratch.active;
    const auto imageBase = plan.descriptorSources.size();
    active.assign(imageBase + plan.info.images.size(), 1u);
    auto& activeFlat = scratch.activeFlat;
    activeFlat.assign(plan.srtReads.size(), 1u);
    if (!plan.controlFlow.empty()) {
        for (const auto& block : plan.controlFlow) {
            for (const auto source : block.sources) {
                if (source >= active.size()) return refuse();
                active[source] = 0u;
            }
            for (const auto image : block.images) {
                if (image >= plan.info.images.size()) return refuse();
                active[imageBase + image] = 0u;
            }
            for (const auto slot : block.flatSlots) {
                if (slot >= activeFlat.size()) return refuse();
                activeFlat[slot] = 0u;
            }
        }
        auto& visited = scratch.visited;
        visited.assign(plan.controlFlow.size(), 0u);
        auto& pending = scratch.pending;
        pending.assign(1, 0u);
        while (!pending.empty()) {
            const auto index = pending.back();
            pending.pop_back();
            if (index >= visited.size()) return refuse();
            if (visited[index]) continue;
            visited[index] = 1u;
            const auto& block = plan.controlFlow[index];
            for (const auto source : block.sources) active[source] = 1u;
            for (const auto image : block.images) active[imageBase + image] = 1u;
            for (const auto slot : block.flatSlots) activeFlat[slot] = 1u;
            std::uint64_t condition = 0;
            bool cleanEvaluable = false;
            {
                const SrtBranchScope branch;
                const bool hasCondition = !plan.compact.values.empty() ? plan.compact.conditions[index] != CompactResourcePlan::NoValue : block.condition != nullptr;
                cleanEvaluable = hasCondition && runtime.readSpecializationMemory != nullptr && conditionRoots[index] != NoNode && evaluate(frame, conditionRoots[index], condition);
            }
            if (frame.nullRoot) return refuse();
            if (cleanEvaluable) {
                if (block.successors.size() < 2) return refuse();
                pending.push_back(block.successors[static_cast<std::uint32_t>(condition) != 0u ? 0u : 1u]);
            } else {
                pending.insert(pending.end(), block.successors.begin(), block.successors.end());
            }
        }
    }
    if (!plan.controlFlow.empty() && !ApplySourceBlockGuards(plan, scratch.visited, active)) return refuse();
    auto& evaluated = scratch.evaluated;
    evaluated.clear();
    evaluated.reserve(plan.materializationSources.size());
    for (const auto sourceIndex : plan.materializationSources) {
        if (sourceIndex >= plan.descriptorSources.size()) return refuse();
        const auto& source = plan.descriptorSources[sourceIndex];
        DescriptorValue value;
        value.dwordCount = source.dwordCount;
        if (active[sourceIndex]) {
            for (std::uint32_t dword = 0; dword < source.dwordCount; ++dword) {
                std::uint64_t word = 0;
                frame.descriptorBytes = source.dwordCount > 1u ? static_cast<std::size_t>(source.dwordCount - dword) * sizeof(std::uint32_t) : 0u;
                const bool ok = evaluate(frame, sourceDwords[sourceIndex][dword], word);
                frame.descriptorBytes = 0u;
                if (!ok) return refuse();
                value.dwords[dword] = static_cast<std::uint32_t>(word);
            }
        }
        evaluated.push_back(value);
    }
    auto& flattened = scratch.flattened;
    flattened.assign(plan.srtReads.size(), 0u);
    for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
        const auto& read = plan.srtReads[slot];
        if (read.flatOffset >= activeFlat.size()) return refuse();
        if (activeFlat[read.flatOffset] == 0u) continue;
        const bool pure = trace != nullptr && read.flatOffset < plan.pureFlatSlots.size() && plan.pureFlatSlots[read.flatOffset] != 0u;
        if (pure) {
            trace->leaf = !plan.compact.values.empty() ? CompactNode::SrtRead(plan, static_cast<std::uint32_t>(slot)).Identity() : IrNode::SrtRead(plan, static_cast<std::uint32_t>(slot)).Identity();
            trace->leafSlot = read.flatOffset;
        }
        std::uint64_t word = 0;
        const bool ok = read.flatOffset < flattened.size() && evaluate(frame, flatRoots[slot], word);
        if (pure) trace->leaf = nullptr;
        if (!ok) return refuse();
        flattened[read.flatOffset] = static_cast<std::uint32_t>(word);
    }
    if (runtime.descriptorScope != nullptr && runtime.descriptorScope(runtime.userContext, 0u) != invalidationsBefore) {
        refuse();
        return attempt + 1u < 3u && run(plan, runtime, results, flat, activeSources);
    }
    results.swap(evaluated);
    activeSources.swap(active);
    flat.assign(flattened.begin(), flattened.end());
    return true;
}

}
