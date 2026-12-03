#include "Optimization/SrtWalker/SrtTape.hpp"
#include "Optimization/SrtWalker/SrtDescriptorEvaluation.hpp"
#include "Optimization/SrtWalker/SrtAddressArithmetic.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"

#include <algorithm>
#include <atomic>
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

template<typename T>
void ReserveMore(std::vector<T>& values, std::size_t extra) {
    const auto needed = values.size() + extra;
    if (needed > values.capacity()) values.reserve(std::max(needed, values.capacity() * 2u));
}

}

class SrtTapeCompiler {
public:
    SrtTapeCompiler(const IrResourcePlan& plan, SrtTape& tape) : plan(plan), tape(tape) {
        contexts.push_back({nullptr, false, true});
        contexts.push_back({nullptr, true, false});
    }

    bool Build() {
        tape.sourceDwords.assign(plan.descriptorSources.size(), {});
        for (auto& dwords : tape.sourceDwords) dwords.fill(SrtTape::NoNode);
        for (const auto index : plan.materializationSources) {
            if (index >= plan.descriptorSources.size()) return false;
            const auto& source = plan.descriptorSources[index];
            if (source.dwordCount > source.dwords.size()) return false;
            for (std::uint32_t dword = 0; dword < source.dwordCount; ++dword) tape.sourceDwords[index][dword] = compile(source.dwords[dword], MainContext, 0);
        }
        tape.flatRoots.resize(plan.srtReads.size());
        for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
            const auto& read = plan.srtReads[slot];
            const bool clean = read.flatOffset < plan.cleanFlatSlots.size() && plan.cleanFlatSlots[read.flatOffset] != 0u;
            tape.flatRoots[slot] = compile(read.value, clean ? CleanContext : MainContext, 0);
        }
        tape.conditionRoots.assign(plan.controlFlow.size(), SrtTape::NoNode);
        for (std::size_t block = 0; block < plan.controlFlow.size(); ++block) {
            if (plan.controlFlow[block].condition != nullptr) tape.conditionRoots[block] = compile(plan.controlFlow[block].condition, CleanContext, 0);
        }
        return !malformed;
    }

private:
    using Op = SrtTape::Op;
    using Node = SrtTape::Node;
    struct Context {
        const IrValue* mask;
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

    std::uint32_t compile(IrValue* raw, std::uint32_t context, std::uint32_t depth) {
        if (raw == nullptr || depth > MaxDepth) return malformedFail();
        IrValue* value = raw->Resolve();
        if (value->HasImmediate()) {
            switch (value->Type()) {
                case IrType::Bool: return constant(value->ImmediateBool() ? 1u : 0u);
                case IrType::U8: return constant(value->ImmediateU8());
                case IrType::U16: return constant(value->ImmediateU16());
                case IrType::U32: return constant(value->ImmediateU32());
                case IrType::U64: return constant(value->ImmediateU64());
                case IrType::F32: return constant(float32Bits(value->ImmediateF32()));
                default: return fail();
            }
        }
        if (value->Opcode() == IrOpcode::Void) return fail();
        const auto mask = contexts[context].mask;
        if (mask != nullptr && IsRuntimeSelect(value->Opcode()) && value->ArgumentCount() == 3 && ActiveMaskImplies(plan, mask, value->Argument(0))) return compile(value->Argument(1), context, depth + 1);
        const auto key = std::make_pair(static_cast<const IrValue*>(value), context);
        if (const auto found = built.find(key); found != built.end()) return found->second == Building ? fail() : found->second;
        built.emplace(key, Building);
        const auto index = build(value, context, depth);
        built[key] = index;
        return index;
    }

    std::uint32_t operation(Op op, IrValue* value, std::uint32_t context, std::uint32_t depth, std::uint8_t count) {
        if (value->ArgumentCount() < count) return malformedFail();
        Node node;
        node.op = op;
        node.argumentCount = count;
        for (std::uint8_t index = 0; index < count; ++index) node.arguments[index] = compile(value->Argument(index), context, depth + 1);
        return emit(node);
    }

    std::uint32_t build(IrValue* value, std::uint32_t context, std::uint32_t depth) {
        const auto current = contexts[context];
        switch (value->Opcode()) {
            case IrOpcode::GetUserData: {
                if (value->ArgumentCount() < 1 || value->Argument(0) == nullptr) return malformedFail();
                const auto reg = RegIndex(static_cast<ScalarReg>(value->Argument(0)->Register().index));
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
                IrValue* resolved = ResolveInvariantPhi(plan, value);
                return resolved != nullptr ? compile(resolved, context, depth + 1) : fail();
            }
            case IrOpcode::ReadFirstLane: {
                if (value->ArgumentCount() < 2) return malformedFail();
                IrValue* laneMask = value->Argument(1);
                contexts.push_back({laneMask != nullptr ? laneMask->Resolve() : nullptr, current.clean, current.cleanSlots});
                return compile(value->Argument(0), static_cast<std::uint32_t>(contexts.size() - 1), depth + 1);
            }
            case IrOpcode::BitCastU32F32:
            case IrOpcode::BitCastF32U32:
                if (value->ArgumentCount() < 1) return malformedFail();
                return compile(value->Argument(0), context, depth + 1);
            case IrOpcode::CompositeExtractU64:
            case IrOpcode::CompositeExtractU32x2: {
                if (value->ArgumentCount() < 2) return malformedFail();
                IrValue* index = value->Argument(1)->Resolve();
                if (!index->HasImmediate() || index->Type() != IrType::U32) return fail();
                const auto component = index->ImmediateU32();
                if (component >= 2u) return fail();
                if (value->Opcode() == IrOpcode::CompositeExtractU64) {
                    Node node;
                    node.op = Op::ExtractHalf;
                    node.component = static_cast<std::uint8_t>(component);
                    node.argumentCount = 1;
                    node.arguments[0] = compile(value->Argument(0), context, depth + 1);
                    return emit(node);
                }
                IrValue* source = value->Argument(0)->Resolve();
                if (source->Opcode() == IrOpcode::Void) return fail();
                if (source->Opcode() == IrOpcode::CompositeConstructU32x2) {
                    if (source->ArgumentCount() <= component) return malformedFail();
                    return compile(source->Argument(component), context, depth + 1);
                }
                if (source->Opcode() == IrOpcode::IAddCarry32) {
                    if (source->ArgumentCount() < 2) return malformedFail();
                    Node node;
                    node.op = Op::AddCarry;
                    node.component = static_cast<std::uint8_t>(component);
                    node.argumentCount = 2;
                    node.arguments[0] = compile(source->Argument(0), context, depth + 1);
                    node.arguments[1] = compile(source->Argument(1), context, depth + 1);
                    return emit(node);
                }
                return fail();
            }
            case IrOpcode::CompositeConstructU64: return operation(Op::ConstructU64, value, context, depth, 2);
            case IrOpcode::ReadConst: {
                if (value->ArgumentCount() < 2) return malformedFail();
                IrValue* slot = value->Argument(1)->Resolve();
                if (!slot->HasImmediate() || slot->Type() != IrType::U32 || slot->ImmediateU32() >= plan.srtReads.size()) return fail();
                const auto index = slot->ImmediateU32();
                const bool clean = current.cleanSlots && index < plan.cleanFlatSlots.size() && plan.cleanFlatSlots[index] != 0u;
                return compile(plan.srtReads[index].value, clean ? CleanContext : context, depth + 1);
            }
            case IrOpcode::LoadAddressU32:
            case IrOpcode::ReadConstBuffer: {
                if (!IsRawRead(plan, *value)) return fail();
                if (value->ArgumentCount() < 2) return malformedFail();
                if (value->Flags<MemoryFlags>().index >= plan.memoryInfo.size()) return fail();
                const auto& memory = plan.memoryInfo[value->Flags<MemoryFlags>().index];
                IrValue* handle = value->Argument(0)->Resolve();
                if (handle->Opcode() == IrOpcode::Void) return fail();
                if (handle->ArgumentCount() < 2) return malformedFail();
                Node node;
                node.op = value->Opcode() == IrOpcode::ReadConstBuffer ? Op::ReadConstBuffer : Op::Read;
                node.clean = current.clean;
                node.loaded = LoadedFromMemory(*handle);
                node.source = value;
                if (IrValue* low = handle->Argument(0); low != nullptr) {
                    low = low->Resolve();
                    if (!low->HasImmediate() && low->Opcode() == IrOpcode::GetUserData && low->ArgumentCount() >= 1 && low->Argument(0) != nullptr) {
                        const auto reg = RegIndex(static_cast<ScalarReg>(low->Argument(0)->Register().index));
                        if (reg >= plan.userDataBase && reg - plan.userDataBase < SrtUserDataUse::TrackedWords) node.baseWord = static_cast<std::int32_t>(reg - plan.userDataBase);
                    }
                }
                const auto immediate = static_cast<std::int64_t>(static_cast<std::int32_t>(memory.offset));
                node.immediate = static_cast<std::uint64_t>(immediate);
                node.arguments[0] = compile(handle->Argument(0), context, depth + 1);
                node.arguments[1] = compile(handle->Argument(1), context, depth + 1);
                node.arguments[2] = compile(value->Argument(1), context, depth + 1);
                node.argumentCount = 3;
                if (node.op == Op::ReadConstBuffer) {
                    if (handle->ArgumentCount() != 4u || immediate < 0) return fail();
                    node.arguments[3] = compile(handle->Argument(2), context, depth + 1);
                    node.arguments[4] = compile(handle->Argument(3), context, depth + 1);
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
            case IrOpcode::ConvertF32U32: return operation(Op::ConvertF32U32, value, context, depth, 1);
            case IrOpcode::ConvertU32F32: return operation(Op::ConvertU32F32, value, context, depth, 1);
            case IrOpcode::FPMul32: return operation(Op::FPMul32, value, context, depth, 2);
            case IrOpcode::FPTrunc32: return operation(Op::FPTrunc32, value, context, depth, 1);
            case IrOpcode::FPIsNan32: return operation(Op::FPIsNan32, value, context, depth, 1);
            case IrOpcode::FPOrdLessThanEqual32: return operation(Op::FPOrdLessThanEqual32, value, context, depth, 2);
            case IrOpcode::FPOrdGreaterThanEqual32: return operation(Op::FPOrdGreaterThanEqual32, value, context, depth, 2);
            case IrOpcode::FPUnordLessThanEqual32: return operation(Op::FPUnordLessThanEqual32, value, context, depth, 2);
            case IrOpcode::FPUnordGreaterThanEqual32: return operation(Op::FPUnordGreaterThanEqual32, value, context, depth, 2);
            case IrOpcode::BitwiseAnd32: return operation(Op::BitwiseAnd32, value, context, depth, 2);
            case IrOpcode::BitwiseAnd64: return operation(Op::BitwiseAnd64, value, context, depth, 2);
            case IrOpcode::BitwiseOr32: return operation(Op::BitwiseOr32, value, context, depth, 2);
            case IrOpcode::BitwiseXor32: return operation(Op::BitwiseXor32, value, context, depth, 2);
            case IrOpcode::BitwiseNot32: return operation(Op::BitwiseNot32, value, context, depth, 1);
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
    std::map<std::pair<const IrValue*, std::uint32_t>, std::uint32_t> built;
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
    SrtTapeCompiler compiler(plan, *tape);
    if (!compiler.Build()) return nullptr;
    static std::atomic<std::uint64_t> nextReplayId{0};
    tape->replayId = nextReplayId.fetch_add(1, std::memory_order_relaxed);
    for (const auto& node : tape->nodes) {
        if (node.op == Op::Read || node.op == Op::ReadConstBuffer) ++tape->readNodes;
    }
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
    SrtReplay* recording = nullptr;
};

bool SrtTape::evaluate(Frame& frame, std::uint32_t index, std::uint64_t& result) const {
    const auto state = frame.states[index];
    if (state == 1) {
        result = frame.values[index];
        return true;
    }
    if (state == 2) return false;
    std::uint64_t value = 0;
    const auto& node = nodes[index];
    const bool evaluated = compute(frame, node, value);
    if (frame.recording != nullptr && frame.recording->valid) {
        const bool branch = SrtEvaluatingBranch();
        if (!evaluated && !frame.recording->allowFailedSteps) {
            frame.recording->valid = false;
            frame.recording->refusal = branch ? SrtReplay::Refusal::Condition : SrtReplay::Refusal::Operand;
        } else {
            frame.recording->steps.push_back({static_cast<std::uint16_t>(index), static_cast<std::uint8_t>(frame.descriptorBytes), frame.addressDepth != 0u,
                branch, SrtReplay::Guard::None, false, !evaluated});
            frame.recording->hasFailedSteps |= !evaluated;
        }
    }
    frame.states[index] = evaluated ? 1 : 2;
    if (evaluated) {
        frame.values[index] = value;
        result = value;
    }
    return evaluated;
}

bool SrtTape::compute(Frame& frame, const Node& node, std::uint64_t& result) const {
    const auto guardFirstOperand = [&](SrtReplay::Guard guard, bool expected) {
        if (frame.recording != nullptr && frame.recording->valid) {
            frame.recording->steps.push_back({static_cast<std::uint16_t>(node.arguments[0]), 0, false, false, guard, expected});
        }
    };
    if (node.op == Op::LogicalAnd || node.op == Op::LogicalOr) {
        const bool decisive = node.op == Op::LogicalOr;
        std::uint64_t first = 0;
        std::uint64_t second = 0;
        const bool firstEvaluated = evaluate(frame, node.arguments[0], first);
        if (firstEvaluated) guardFirstOperand(SrtReplay::Guard::Nonzero, first != 0u);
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
        const auto firstWord = static_cast<std::uint32_t>(first);
        if (firstEvaluated) guardFirstOperand(greater ? SrtReplay::Guard::WordNonzero : SrtReplay::Guard::WordMax,
                                             greater ? firstWord != 0u : firstWord == 0xffffffffu);
        if (firstEvaluated && firstWord == (greater ? 0u : 0xffffffffu)) {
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
    std::array<std::uint64_t, 5> operand{};
    std::int32_t origin = -1;
    const bool addressCone = node.op == Op::Read || node.op == Op::ReadConstBuffer;
    for (std::uint8_t index = 0; index < node.argumentCount; ++index) {
        if (index == 0 && node.baseWord >= 0 && frame.runtime.userDataUse != nullptr && static_cast<std::size_t>(node.baseWord) < frame.runtime.userData.size()) {
            origin = node.baseWord;
            operand[0] = frame.runtime.userData[static_cast<std::size_t>(origin)];
            if (frame.runtime.userDataUse != nullptr) frame.runtime.userDataUse->asBase |= std::uint64_t {1} << origin;
            continue;
        }
        const auto argument = node.arguments[index];
        const auto& child = nodes[argument];
        if (child.op == Op::Const && frame.recording == nullptr) {
            operand[index] = child.immediate;
            continue;
        }
        if (frame.states != nullptr && frame.states[argument] == 1 && child.op != Op::Read && child.op != Op::ReadConstBuffer) {
            operand[index] = frame.values[argument];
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
        default: return applyOperation(node.op, node.component, a, b, c, d, result);
    }
}

bool SrtTape::applyOperation(Op op, unsigned component, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint64_t d, std::uint64_t& result) {
    switch (op) {
        case Op::ExtractHalf: result = static_cast<std::uint32_t>(a >> (component * 32u)); return true;
        case Op::AddCarry: {
            const auto sum = static_cast<std::uint64_t>(static_cast<std::uint32_t>(a)) + static_cast<std::uint32_t>(b);
            result = component == 0u ? static_cast<std::uint32_t>(sum) : static_cast<std::uint32_t>(sum >> 32u);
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
        case Op::FPMul32: result = float32Bits(float32(a) * float32(b)); return true;
        case Op::FPTrunc32: result = float32Bits(std::trunc(float32(a))); return true;
        case Op::FPIsNan32: result = std::isnan(float32(a)) ? 1u : 0u; return true;
        case Op::FPOrdLessThanEqual32: result = float32(a) <= float32(b) ? 1u : 0u; return true;
        case Op::FPOrdGreaterThanEqual32: result = float32(a) >= float32(b) ? 1u : 0u; return true;
        case Op::FPUnordLessThanEqual32: result = !(float32(a) > float32(b)) ? 1u : 0u; return true;
        case Op::FPUnordGreaterThanEqual32: result = !(float32(a) < float32(b)) ? 1u : 0u; return true;
        case Op::IAdd32: result = static_cast<std::uint32_t>(a + b); return true;
        case Op::IAdd64: result = a + b; return true;
        case Op::ISub32: result = static_cast<std::uint32_t>(a - b); return true;
        case Op::ISub64: result = a - b; return true;
        case Op::IMul32: result = static_cast<std::uint32_t>(a * b); return true;
        case Op::IMul64: result = a * b; return true;
        case Op::SMin32: result = static_cast<std::uint32_t>(std::min(std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(a)), std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(b)))); return true;
        case Op::UMin32: result = std::min(static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b)); return true;
        case Op::BitwiseAnd32: result = static_cast<std::uint32_t>(a & b); return true;
        case Op::BitwiseAnd64: result = a & b; return true;
        case Op::BitwiseOr32: result = static_cast<std::uint32_t>(a | b); return true;
        case Op::BitwiseXor32: result = static_cast<std::uint32_t>(a ^ b); return true;
        case Op::BitwiseNot32: result = ~static_cast<std::uint32_t>(a); return true;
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
        case Op::ULessThan32:
        case Op::UGreaterThan32: return false;
        case Op::LogicalAnd:
        case Op::LogicalOr: return false;
        case Op::LogicalXor: result = (a != 0u) != (b != 0u) ? 1u : 0u; return true;
        case Op::LogicalNot: result = a == 0u ? 1u : 0u; return true;
        case Op::Fail:
        case Op::Const:
        case Op::UserData:
        case Op::ShaderBase:
        case Op::Read:
        case Op::ReadConstBuffer: return false;
    }
    return false;
}

bool SrtTape::Run(const IrResourcePlan& plan, const SrtRuntime& runtime, std::vector<DescriptorValue>& results, std::vector<std::uint32_t>& flat, std::vector<std::uint8_t>& activeSources) const {
    if (!plan.srtPlanComplete) return false;
    if (std::any_of(plan.cleanFlatSlots.begin(), plan.cleanFlatSlots.end(), [](std::uint8_t clean) { return clean != 0u; }) && runtime.readSpecializationMemory == nullptr) return false;
    auto* trace = runtime.readTrace;
    const auto leavesBefore = trace != nullptr ? trace->leaves.size() : 0;
    const auto readsBefore = trace != nullptr ? trace->otherReads.size() : 0;
    auto* use = runtime.userDataUse;
    const auto baseBefore = use != nullptr ? use->asBase : 0;
    const auto valueBefore = use != nullptr ? use->asValue : 0;
    const auto useReadsBefore = use != nullptr ? use->reads.size() : 0;
    if (use != nullptr) ReserveMore(use->reads, readNodes);
    if (trace != nullptr) ReserveMore(trace->otherReads, readNodes);
    const auto refuse = [&] {
        if (runtime.replay != nullptr) {
            runtime.replay->valid = false;
            runtime.replay->refusal = SrtReplay::Refusal::Walk;
        }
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
    if (runtime.replay != nullptr && !Verified() && nodes.size() <= ReplayNodeLimit && use != nullptr) {
        const bool allowFailedSteps = runtime.replay->allowFailedSteps;
        *runtime.replay = {};
        runtime.replay->allowFailedSteps = allowFailedSteps;
        runtime.replay->valid = true;
        frame.recording = runtime.replay;
    }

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
                cleanEvaluable = block.condition != nullptr && runtime.readSpecializationMemory != nullptr && conditionRoots[index] != NoNode && evaluate(frame, conditionRoots[index], condition);
            }
            if (frame.nullRoot) return refuse();
            if (cleanEvaluable) {
                if (block.successors.size() < 2) return refuse();
                const bool taken = static_cast<std::uint32_t>(condition) != 0u;
                if (frame.recording != nullptr && frame.recording->valid) {
                    frame.recording->steps.push_back({static_cast<std::uint16_t>(conditionRoots[index]), 0, false, false, SrtReplay::Guard::WordNonzero, taken});
                }
                pending.push_back(block.successors[taken ? 0u : 1u]);
            } else {
                pending.insert(pending.end(), block.successors.begin(), block.successors.end());
            }
        }
    }
    if (!plan.controlFlow.empty() && !ApplySourceBlockGuards(plan, scratch.visited, active)) return refuse();
    auto& evaluated = scratch.evaluated;
    evaluated.clear();
    evaluated.reserve(plan.materializationSources.size());
    if (frame.recording != nullptr && frame.recording->valid) frame.recording->sources.reserve(plan.materializationSources.size());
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
        if (frame.recording != nullptr && frame.recording->valid) {
            auto roots = sourceDwords[sourceIndex];
            if (!active[sourceIndex]) roots.fill(NoNode);
            frame.recording->sources.push_back(roots);
        }
        evaluated.push_back(value);
    }
    auto& flattened = scratch.flattened;
    flattened.assign(plan.srtReads.size(), 0u);
    if (frame.recording != nullptr && frame.recording->valid) frame.recording->flat.assign(flattened.size(), NoNode);
    for (std::size_t slot = 0; slot < plan.srtReads.size(); ++slot) {
        const auto& read = plan.srtReads[slot];
        if (read.flatOffset >= activeFlat.size()) return refuse();
        if (activeFlat[read.flatOffset] == 0u) continue;
        const bool pure = trace != nullptr && read.flatOffset < plan.pureFlatSlots.size() && plan.pureFlatSlots[read.flatOffset] != 0u;
        if (pure) {
            trace->leaf = read.value->Resolve();
            trace->leafSlot = read.flatOffset;
        }
        std::uint64_t word = 0;
        const bool ok = read.flatOffset < flattened.size() && evaluate(frame, flatRoots[slot], word);
        if (pure) trace->leaf = nullptr;
        if (!ok) return refuse();
        flattened[read.flatOffset] = static_cast<std::uint32_t>(word);
        if (frame.recording != nullptr && frame.recording->valid) frame.recording->flat[read.flatOffset] = flatRoots[slot];
    }
    if (runtime.descriptorScope != nullptr && runtime.descriptorScope(runtime.userContext, 0u) != invalidationsBefore) {
        refuse();
        return attempt + 1u < 3u && Run(plan, runtime, results, flat, activeSources);
    }
    if (frame.recording != nullptr && frame.recording->valid) {
        frame.recording->descriptors = evaluated;
        compileReplay(*frame.recording, frame);
    }
    results.swap(evaluated);
    activeSources.swap(active);
    flat.assign(flattened.begin(), flattened.end());
    return true;
}

struct SrtReplay::Program {
    using Op = SrtTape::Op;
    using Operand = std::uint16_t;
    static constexpr Operand Literal = SrtTape::ReplayNodeLimit;
    static constexpr Operand UserWord = Literal * 2u;
    static constexpr Operand ShaderBase = UserWord * 2u;
    static constexpr Operand Zero = ShaderBase + 1u;
    static constexpr Operand Absent = Zero + 1u;
    enum class Kind : std::uint8_t { Read, IndexedRead, ConstBuffer, Guard, Arithmetic, Compare };
    enum Flag : std::uint8_t { Loaded = 1, Clean = 2, Branch = 4, Failure = 8 };

    struct Instruction {
        std::array<Operand, 5> operands{};
        std::uint16_t result = 0;
        Kind kind = Kind::Arithmetic;
        std::uint8_t flags = 0;
        std::uint8_t descriptorBytes = 0;
        std::uint8_t readRun = 1;
        std::uint8_t component = 0;
        Op op = Op::Fail;
        Guard guard = Guard::None;
        std::int64_t offset = 0;
    };

    struct DescriptorWord {
        std::uint32_t descriptor;
        Operand operand;
        std::uint8_t word;
    };

    struct FlatWord {
        std::uint32_t slot;
        Operand operand;
    };

    static constexpr std::size_t MaxReadRun = 16;
    std::vector<Instruction> instructions;
    std::vector<std::uint64_t> literals;
    std::vector<DescriptorWord> descriptorWords;
    std::vector<FlatWord> flatWords;
    std::size_t userWords = 0;
    std::vector<Step> steps;
    std::vector<std::array<std::uint32_t, 8>> sources;
    std::vector<std::uint32_t> flat;

    bool Matches(const SrtReplay& replay, std::size_t wordCount) const {
        if (userWords != wordCount || steps.size() != replay.steps.size()) return false;
        const bool sameSteps = [&] {
            if constexpr (std::has_unique_object_representations_v<Step>) {
                return steps.empty() || std::memcmp(steps.data(), replay.steps.data(), steps.size() * sizeof(Step)) == 0;
            }
            return steps == replay.steps;
        }();
        return sameSteps && sources == replay.sources && flat == replay.flat;
    }

    static bool Compare(Guard guard, std::uint64_t value) {
        switch (guard) {
        case Guard::Nonzero: return value != 0u;
        case Guard::WordNonzero: return static_cast<std::uint32_t>(value) != 0u;
        case Guard::WordMax: return static_cast<std::uint32_t>(value) == 0xffffffffu;
        case Guard::None: break;
        }
        return false;
    }
};

std::size_t SrtReplay::ReplayBytes() const {
    return sizeof(SrtReplay) + sizeof(Program) + descriptors.capacity() * sizeof(DescriptorValue) +
        program->instructions.capacity() * sizeof(Program::Instruction) + program->literals.capacity() * sizeof(std::uint64_t) +
        program->descriptorWords.capacity() * sizeof(Program::DescriptorWord) + program->flatWords.capacity() * sizeof(Program::FlatWord) +
        program->steps.capacity() * sizeof(Step) + program->sources.capacity() * sizeof(std::array<std::uint32_t, 8>) +
        program->flat.capacity() * sizeof(std::uint32_t);
}

void SrtTape::compileReplay(SrtReplay& replay, const Frame& frame) const {
    using Program = SrtReplay::Program;
    using Operand = Program::Operand;
    using Kind = Program::Kind;
    struct Entry {
        std::uint64_t tape = 0;
        std::shared_ptr<const Program> program;
    };
    struct ReplayCache {};
    using Ways = std::array<Entry, 2>;
    auto& sets = HostThreadLocal<std::array<Ways, 32>, ReplayCache>();
    auto& ways = sets[replayId % sets.size()];
    replay.flatCount = replay.flat.size();
    for (auto& entry : ways) {
        if (entry.tape != replayId || entry.program == nullptr || !entry.program->Matches(replay, frame.runtime.userData.size())) continue;
        replay.program = entry.program;
        if (&entry != &ways.front()) std::swap(entry, ways.front());
        std::vector<SrtReplay::Step>().swap(replay.steps);
        std::vector<std::array<std::uint32_t, 8>>().swap(replay.sources);
        std::vector<std::uint32_t>().swap(replay.flat);
        return;
    }
    auto program = std::make_shared<Program>();
    program->userWords = frame.runtime.userData.size();
    program->instructions.reserve(replay.steps.size() / 2u);
    std::array<Operand, ReplayNodeLimit> output;
    std::fill_n(output.data(), nodes.size(), Program::Absent);
    const auto literal = [&](std::uint64_t value) -> Operand {
        if (value == 0u) return Program::Zero;
        const auto slot = static_cast<Operand>(Program::Literal + program->literals.size());
        program->literals.push_back(value);
        return slot;
    };
    const auto isLiteral = [](Operand operand) { return operand == Program::Zero || (operand >= Program::Literal && operand < Program::UserWord); };
    const auto guard = [&](Operand operand, SrtReplay::Guard compare, bool expected, ReplayResult mismatch = ReplayResult::Branch) {
        if (!isLiteral(operand)) {
            program->instructions.push_back({.operands = {operand}, .kind = Kind::Guard, .flags = static_cast<std::uint8_t>(mismatch), .component = static_cast<std::uint8_t>(expected), .guard = compare});
        }
    };

    for (const auto& step : replay.steps) {
        const auto& node = nodes[step.node];
        auto& result = output[step.node];
        if (step.guard != SrtReplay::Guard::None) {
            guard(result, step.guard, step.expected);
            continue;
        }
        if (node.op == Op::Fail) continue;
        if (node.op == Op::Const) {
            result = literal(node.immediate);
            continue;
        }
        if (node.op == Op::ShaderBase) {
            result = Program::ShaderBase;
            continue;
        }
        if (node.op == Op::UserData && !step.failed && node.immediate < Program::ShaderBase - Program::UserWord) {
            result = static_cast<Operand>(Program::UserWord + node.immediate);
            continue;
        }
        if (node.op == Op::UserData) {
            if (step.failed) continue;
            program->instructions.push_back({.operands = {Program::Zero}, .result = static_cast<Operand>(step.node), .kind = Kind::Arithmetic, .op = Op::UserData,
                .offset = static_cast<std::int64_t>(node.immediate)});
            result = static_cast<Operand>(step.node);
            continue;
        }

        Program::Instruction inst{};
        inst.result = static_cast<Operand>(step.node);
        inst.op = node.op;
        inst.component = node.component;
        inst.flags = (node.loaded ? Program::Loaded : 0u) | (node.clean ? Program::Clean : 0u) |
            (step.branch ? Program::Branch : 0u) | (step.failed ? Program::Failure : 0u);
        inst.descriptorBytes = step.nested ? 0u : step.descriptorBytes;
        bool missingOperand = false;
        for (std::size_t index = 0; index < node.argumentCount; ++index) {
            if (index == 0 && node.baseWord >= 0 && static_cast<std::size_t>(node.baseWord) < program->userWords) {
                inst.operands[index] = static_cast<Operand>(Program::UserWord + node.baseWord);
            } else {
                inst.operands[index] = output[node.arguments[index]];
            }
            missingOperand |= inst.operands[index] == Program::Absent;
        }

        const bool logical = node.op == Op::LogicalAnd || node.op == Op::LogicalOr;
        const bool ordered = node.op == Op::ULessThan32 || node.op == Op::UGreaterThan32;
        if (logical || ordered) {
            const bool greater = node.op == Op::UGreaterThan32;
            const auto firstGuard = logical ? SrtReplay::Guard::Nonzero : greater ? SrtReplay::Guard::WordNonzero : SrtReplay::Guard::WordMax;
            const bool firstDecisive = node.op == Op::LogicalOr || node.op == Op::ULessThan32;
            const auto first = inst.operands[0];
            const auto second = inst.operands[1];
            if (first != Program::Absent && Program::Compare(firstGuard, frame.values[node.arguments[0]]) == firstDecisive) {
                result = literal(node.op == Op::LogicalOr);
                continue;
            }
            if (first == Program::Absent && second != Program::Absent) {
                const auto secondGuard = logical ? SrtReplay::Guard::Nonzero : greater ? SrtReplay::Guard::WordMax : SrtReplay::Guard::WordNonzero;
                const bool secondDecisive = logical ? node.op == Op::LogicalOr : greater;
                guard(second, secondGuard, secondDecisive != step.failed, step.failed ? ReplayResult::ConditionChanged : ReplayResult::Read);
                if (!step.failed) result = literal(node.op == Op::LogicalOr);
                continue;
            }
            if (missingOperand) continue;
            inst.kind = Kind::Compare;
        } else {
            if (missingOperand) continue;
            if (node.op == Op::Read) {
                inst.offset = static_cast<std::int64_t>(node.immediate) & ~std::int64_t{3};
                if (isLiteral(inst.operands[2])) {
                    inst.kind = Kind::Read;
                    inst.offset += static_cast<std::uint32_t>(frame.values[node.arguments[2]]) & ~3u;
                } else {
                    inst.kind = Kind::IndexedRead;
                }
            } else if (node.op == Op::ReadConstBuffer) {
                inst.kind = Kind::ConstBuffer;
                inst.offset = static_cast<std::int64_t>(node.immediate);
            } else if ((node.op < Op::ConvertF32U32 || node.op > Op::FPUnordGreaterThanEqual32) &&
                       std::all_of(inst.operands.begin(), inst.operands.begin() + node.argumentCount, isLiteral)) {
                if (!step.failed) result = literal(frame.values[step.node]);
                continue;
            } else {
                std::fill(inst.operands.begin() + node.argumentCount, inst.operands.end(), Program::Zero);
            }
        }
        program->instructions.push_back(inst);
        if (!step.failed) result = inst.result;
    }

    for (std::size_t descriptor = 0; descriptor < replay.descriptors.size(); ++descriptor) {
        for (std::size_t word = 0; word < replay.descriptors[descriptor].dwordCount; ++word) {
            const auto node = replay.sources[descriptor][word];
            if (node != NoNode && !isLiteral(output[node])) {
                program->descriptorWords.push_back({static_cast<std::uint32_t>(descriptor), output[node], static_cast<std::uint8_t>(word)});
            }
        }
    }
    for (std::size_t slot = 0; slot < replay.flat.size(); ++slot) {
        const auto node = replay.flat[slot];
        if (node != NoNode && output[node] != Program::Zero) {
            program->flatWords.push_back({static_cast<std::uint32_t>(slot), output[node]});
        }
    }
    for (std::size_t first = 0; first < program->instructions.size();) {
        auto& start = program->instructions[first];
        std::size_t count = 1;
        if (start.kind == Kind::Read && (start.flags & (Program::Failure | Program::Loaded | Program::Branch)) == 0u) {
            while (count < Program::MaxReadRun && first + count < program->instructions.size()) {
                const auto& next = program->instructions[first + count];
                if (next.kind != Kind::Read || next.flags != start.flags || next.operands[0] != start.operands[0] ||
                    next.operands[1] != start.operands[1] || next.offset != start.offset + static_cast<std::int64_t>(count * sizeof(std::uint32_t))) break;
                ++count;
            }
        }
        start.readRun = static_cast<std::uint8_t>(count);
        first += count;
    }
    program->steps = std::move(replay.steps);
    program->sources = std::move(replay.sources);
    program->flat = std::move(replay.flat);
    ways.back() = std::move(ways.front());
    ways.front() = {replayId, program};
    replay.program = std::move(program);
}

SrtTape::ReplayResult SrtTape::RunReplay(const SrtReplay& replay, const SrtRuntime& runtime, std::span<DescriptorValue> buffers, std::size_t imageCount, std::span<std::uint32_t> flat, std::span<DescriptorValue> images) {
    using Program = SrtReplay::Program;
    using Kind = Program::Kind;
    if (replay.program == nullptr) return ReplayResult::Read;
    const auto& program = *replay.program;
    if (runtime.userData.size() != program.userWords || buffers.size() > replay.descriptors.size() || flat.size() < replay.flatCount ||
        runtime.descriptorScope == nullptr || imageCount > replay.descriptors.size() - buffers.size() ||
        (!images.empty() && images.size() != imageCount)) return ReplayResult::Read;
    std::array<std::uint64_t, ReplayNodeLimit> values;
    const auto operand = [&](Program::Operand slot) -> std::uint64_t {
        if (slot < Program::Literal) return values[slot];
        if (slot < Program::UserWord) return program.literals[slot - Program::Literal];
        if (slot < Program::ShaderBase) return runtime.userData[slot - Program::UserWord];
        return slot == Program::ShaderBase ? runtime.shaderBase : 0u;
    };
    const auto invalidations = runtime.descriptorScope(runtime.userContext, 0u);
    for (std::size_t index = 0; index < program.instructions.size(); ++index) {
        const auto& inst = program.instructions[index];
        auto& result = values[inst.result];
        switch (inst.kind) {
        case Kind::Guard:
            if (Program::Compare(inst.guard, operand(inst.operands[0])) != (inst.component != 0u)) return static_cast<ReplayResult>(inst.flags);
            break;
        case Kind::Arithmetic: {
            if (inst.op == Op::UserData) {
                result = runtime.userData[static_cast<std::size_t>(inst.offset)];
                break;
            }
            const bool evaluated = applyOperation(inst.op, inst.component, operand(inst.operands[0]), operand(inst.operands[1]), operand(inst.operands[2]), operand(inst.operands[3]), result);
            if (evaluated == ((inst.flags & Program::Failure) != 0)) return evaluated ? ReplayResult::ConditionChanged : ReplayResult::Read;
            break;
        }
        case Kind::Compare: {
            const auto a = operand(inst.operands[0]);
            const auto b = operand(inst.operands[1]);
            if (inst.op == Op::LogicalAnd || inst.op == Op::LogicalOr) result = b != 0u;
            else if (inst.op == Op::ULessThan32) result = static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b);
            else result = static_cast<std::uint32_t>(a) > static_cast<std::uint32_t>(b);
            break;
        }
        case Kind::Read:
        case Kind::IndexedRead:
        case Kind::ConstBuffer: {
            const auto a = operand(inst.operands[0]);
            const auto b = operand(inst.operands[1]);
            const auto readConst = inst.kind == Kind::ConstBuffer;
            const auto base = readConst ? ConstBufferBase(a, b) : ((b << 32u) | static_cast<std::uint32_t>(a)) & AddressMask;
            std::uint64_t address = 0;
            bool evaluated = true;
            if (readConst) {
                const auto offset = static_cast<std::uint64_t>(inst.offset) + static_cast<std::uint32_t>(operand(inst.operands[2]));
                const auto aligned = offset & ~std::uint64_t{3};
                const auto stride = (static_cast<std::uint32_t>(b) >> 16u) & 0x3fffu;
                const auto records = static_cast<std::uint32_t>(operand(inst.operands[3]));
                const auto size = stride == 0u ? records : static_cast<std::uint64_t>(stride) * records;
                if (aligned > size || size - aligned < sizeof(std::uint32_t)) {
                    if ((inst.flags & Program::Failure) != 0) return ReplayResult::ConditionChanged;
                    result = 0u;
                    break;
                }
                address = ((base & ~std::uint64_t{3}) + offset) & ~std::uint64_t{3};
            } else {
                auto offset = inst.offset;
                if (inst.kind == Kind::IndexedRead) offset += static_cast<std::uint32_t>(operand(inst.operands[2])) & ~3u;
                address = (base & ~std::uint64_t{3}) + static_cast<std::uint64_t>(offset);
                evaluated = address <= AddressMask;
            }
            if (evaluated && base == 0u && (inst.flags & Program::Loaded) == 0) return ReplayResult::Read;
            std::uint32_t word = 0;
            if (evaluated) {
                if (inst.readRun > 1u && runtime.readReplay != nullptr &&
                    AddressMask - address >= (inst.readRun - 1u) * sizeof(word)) {
                    std::array<std::uint32_t, Program::MaxReadRun> run;
                    if (runtime.readReplay(runtime.userContext, address, run.data(), inst.readRun, 0u)) {
                        for (std::size_t read = 0; read < inst.readRun; ++read) {
                            values[program.instructions[index + read].result] = run[read];
                        }
                        index += inst.readRun - 1u;
                        break;
                    }
                }
                const auto read = [&] {
                    if ((inst.flags & Program::Loaded) != 0 && runtime.accessible != nullptr &&
                        !runtime.accessible(runtime.userContext, address, sizeof(word))) return false;
                    if (runtime.readReplay != nullptr) {
                        return runtime.readReplay(runtime.userContext, address, &word, 1u, inst.descriptorBytes);
                    }
                    const auto reader = (inst.flags & Program::Clean) != 0 ? runtime.readSpecializationMemory : runtime.readMemory;
                    if (reader == nullptr) {
                        std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof(word));
                        return true;
                    }
                    if (inst.descriptorBytes == 0) return reader(runtime.userContext, address, &word);
                    static_cast<void>(runtime.descriptorScope(runtime.userContext, inst.descriptorBytes));
                    const bool ok = reader(runtime.userContext, address, &word);
                    static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
                    return ok;
                };
                if ((inst.flags & Program::Branch) != 0) {
                    const SrtBranchScope branch;
                    evaluated = read();
                } else {
                    evaluated = read();
                }
            }
            if (evaluated == ((inst.flags & Program::Failure) != 0)) return evaluated ? ReplayResult::ConditionChanged : ReplayResult::Read;
            result = word;
            break;
        }
        }
    }
    if (runtime.descriptorScope(runtime.userContext, 0u) != invalidations) return ReplayResult::Read;
    std::copy_n(replay.descriptors.begin(), buffers.size(), buffers.begin());
    bool imagesChanged = false;
    for (const auto& output : program.descriptorWords) {
        const auto word = static_cast<std::uint32_t>(operand(output.operand));
        if (output.descriptor < buffers.size()) {
            buffers[output.descriptor].dwords[output.word] = word;
        } else if (word != replay.descriptors[output.descriptor].dwords[output.word]) {
            const auto image = output.descriptor - buffers.size();
            if (image >= imageCount) return ReplayResult::SamplerDescriptor;
            if (images.empty()) return ReplayResult::ImageDescriptor;
            if (!imagesChanged) {
                std::copy_n(replay.descriptors.begin() + buffers.size(), images.size(), images.begin());
                imagesChanged = true;
            }
            images[image].dwords[output.word] = word;
        }
    }
    std::fill(flat.begin(), flat.end(), 0u);
    for (const auto& output : program.flatWords) flat[output.slot] = static_cast<std::uint32_t>(operand(output.operand));
    return imagesChanged ? ReplayResult::MatchedImages : ReplayResult::Matched;
}

}
