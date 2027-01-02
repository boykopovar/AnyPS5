#include "IntermediateRepresentation/IrProgram.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/DeadCodeEliminator.hpp"
#include "Optimization/MaskedSelectEliminator.hpp"
#include "StencilReplay.hpp"
#include "RdnaDecoder/RdnaInstruction.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <initializer_list>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

struct Builder {
    IrProgram program;
    IrBlock* block = nullptr;

    Builder() {
        block = &newBlock();
        program.SetEntryBlock(*block);
    }

    IrBlock& newBlock() {
        auto& created = program.CreateBlock();
        program.BlockOrder().push_back(&created);
        program.Metadata().blockInfo.push_back(BlockInfo{created.Id()});
        return created;
    }

    IrValue& constant(std::uint32_t value) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::U32);
        created.SetImmediateU32(value);
        return created;
    }

    IrValue& truth() {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::Bool);
        created.SetImmediateBool(true);
        return created;
    }

    IrValue& emit(IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments, std::uint64_t flags = 0) {
        auto& created = program.CreateValue(opcode, type, flags);
        for (auto* argument : arguments) created.AddArgument(argument);
        block->AppendInstruction(&created);
        return created;
    }

    IrValue& lane() {
        return emit(IrOpcode::LaneId, IrType::U32, {});
    }

    IrValue& mask(std::uint32_t lanes) {
        return emit(IrOpcode::ULessThan32, IrType::Bool, {&lane(), &constant(lanes)});
    }

    IrValue& select(IrValue& condition, IrValue& active, IrValue& inactive) {
        return emit(IrOpcode::SelectU32, IrType::U32, {&condition, &active, &inactive});
    }

    IrValue& add(IrValue& value, std::uint32_t immediate) {
        return emit(IrOpcode::IAdd32, IrType::U32, {&value, &constant(immediate)});
    }

    IrValue& logicalAnd(IrValue& left, IrValue& right) {
        return emit(IrOpcode::LogicalAnd, IrType::Bool, {&left, &right});
    }

    IrValue& threadBit(IrValue& low, IrValue& high) {
        auto& laneId = lane();
        auto& word = select(emit(IrOpcode::ULessThan32, IrType::Bool, {&laneId, &constant(32u)}), low, high);
        auto& shift = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&laneId, &constant(31u)});
        auto& shifted = emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&word, &shift});
        auto& bit = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&shifted, &constant(1u)});
        return emit(IrOpcode::INotEqual32, IrType::Bool, {&bit, &constant(0u)});
    }

    IrValue& ballotBit(IrValue& predicate) {
        auto& ballot = emit(IrOpcode::Ballot, IrType::U32x4, {&predicate});
        auto& low = emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &constant(0u)});
        auto& high = emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &constant(1u)});
        return threadBit(low, high);
    }

    std::pair<IrValue*, IrValue*> ballotWords(IrValue& predicate) {
        auto& ballot = emit(IrOpcode::Ballot, IrType::U32x4, {&predicate});
        return {&emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &constant(0u)}), &emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &constant(1u)})};
    }

    IrValue& wordAnd(IrValue& left, IrValue& right) {
        return emit(IrOpcode::BitwiseAnd32, IrType::U32, {&left, &right});
    }

    IrValue& phi(IrType type, IrBlock& predecessor, IrValue& incoming) {
        auto& created = program.CreateValue(IrOpcode::Phi, type);
        block->AppendInstruction(&created);
        created.AddPhiOperand(&predecessor, &incoming);
        return created;
    }

    void keep(IrValue& value) {
        (void)emit(IrOpcode::ReferenceU32, IrType::Void, {&value});
    }

    std::uint32_t eliminate() {
        const auto removedSelects = MaskedSelectEliminator{}.Eliminate(program).removedSelects;
        if (removedSelects == 0u) return 0u;
        const auto instructions = [&] {
            std::size_t count = 0;
            for (const IrBlock* each : program.BlockOrder()) count += each->Instructions().size();
            return count;
        };
        const auto before = instructions();
        DeadCodeEliminator{}.Eliminate(program);
        if (instructions() != before) throw std::runtime_error("dead code is left after the selects were removed");
        return removedSelects;
    }
};

bool removed(const IrValue& value) {
    return value.Parent() == nullptr;
}

bool expect(const char* name, bool condition) {
    if (!condition) std::fprintf(stderr, "%s\n", name);
    return condition;
}

bool messageSafety(IrShaderStage stage, bool malformed = false, bool allocate = false) {
    IrProgram program;
    program.Resources().stage = stage;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    program.BlockOrder().push_back(&block);
    IrBuilder builder(program);
    builder.SetInsertionPoint(block);
    if (allocate) static_cast<void>(builder.Emit(IrOpcode::MeshAllocate, IrType::Void, {&builder.Constant(0u)}));
    else if (malformed) {
        auto& message = program.CreateValue(IrOpcode::Sendmsg, IrType::Void);
        message.AddArgument(&builder.Constant(0u));
        block.AppendInstruction(&message);
    }
    else static_cast<void>(builder.Emit(IrOpcode::Sendmsg, IrType::Void, {}));
    static_cast<void>(builder.Emit(IrOpcode::Return, IrType::Void, {}));
    return StencilReplaySafe(program);
}

bool run(const char* name, const std::function<bool()>& test) {
    try {
        return expect(name, test());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", name, error.what());
        return false;
    }
}

}

int main() {
    bool passed = true;

    passed &= run("a write read only under its own exec must lose its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& next = b.select(exec, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 1u && removed(written) && !removed(next);
    });

    passed &= run("a write read under a wider exec must keep its select", [] {
        Builder b;
        auto& wide = b.mask(32u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& next = b.select(wide, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a write read under a narrower exec must lose its select", [] {
        Builder b;
        auto& exec = b.mask(32u);
        auto& narrow = b.logicalAnd(exec, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& next = b.select(narrow, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 1u && removed(written);
    });

    passed &= run("a write whose old lanes flow into the next write must keep its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& next = b.select(exec, b.add(old, 2u), written);
        b.keep(next);
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a chain of writes under one exec must collapse once the last one goes", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& first = b.select(exec, b.add(old, 1u), old);
        auto& second = b.select(exec, b.add(first, 2u), first);
        auto& sink = b.select(exec, b.add(second, 3u), old);
        b.keep(sink);
        return b.eliminate() == 2u && removed(first) && removed(second) && !removed(sink);
    });

    passed &= run("a write read through thousands of lane-local values still loses its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrValue* value = &written;
        for (std::uint32_t step = 0; step < 6000u; ++step) value = &b.add(*value, step);
        b.keep(b.select(exec, *value, old));
        return b.eliminate() == 1u && removed(written);
    });

    passed &= run("thousands of lane-local values ending in a wider read keep the select", [] {
        Builder b;
        auto& wide = b.mask(32u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrValue* value = &written;
        for (std::uint32_t step = 0; step < 6000u; ++step) value = &b.add(*value, step);
        b.keep(b.select(wide, *value, old));
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("cross-lane reads must keep the select", [] {
        bool ok = true;
        for (const IrOpcode opcode : {IrOpcode::DppMoveU32, IrOpcode::BpermuteU32, IrOpcode::Permlane16U32, IrOpcode::SwizzleU32}) {
            Builder b;
            auto& exec = b.mask(16u);
            auto& old = b.lane();
            auto& written = b.select(exec, b.add(old, 1u), old);
            auto& read = b.emit(opcode, IrType::U32, {&written, &exec});
            b.keep(b.select(exec, read, old));
            ok &= b.eliminate() == 0u && !removed(written);
        }
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.emit(IrOpcode::INotEqual32, IrType::Bool, {&written, &b.constant(0u)})});
        b.keep(b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)}));
        return ok && b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a first-lane read guarded at both ends loses the source select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& narrow = b.logicalAnd(exec, b.mask(8u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& read = b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&written, &narrow});
        b.keep(b.select(narrow, read, old));
        return b.eliminate() == 1u && removed(written);
    });

    passed &= run("an unguarded first-lane result keeps the source select for empty exec", [] {
        Builder b;
        auto& exec = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.lane(), &b.constant(0u)});
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& empty = b.logicalAnd(exec, b.mask(0u));
        b.keep(b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&written, &empty}));
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a first-lane result read under the write mask keeps the select when read exec is narrower", [] {
        Builder b;
        auto& exec = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.lane(), &b.constant(0u)});
        auto& empty = b.logicalAnd(exec, b.mask(0u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& read = b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&written, &empty});
        b.keep(b.select(exec, read, old));
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a first-lane read under a wider exec keeps the select", [] {
        Builder b;
        auto& wide = b.mask(32u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& read = b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&written, &wide});
        b.keep(b.select(wide, read, old));
        return b.eliminate() == 0u && !removed(written);
    });

    const auto selectedExec = [](bool negate, bool widerArm) {
        Builder b;
        auto& wide = b.mask(32u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& empty = b.logicalAnd(exec, b.mask(0u));
        auto& selector = negate ? b.emit(IrOpcode::LogicalNot, IrType::Bool, {&exec}) : exec;
        auto& later = b.emit(IrOpcode::SelectU1, IrType::Bool, {&selector, negate ? (widerArm ? &wide : &empty) : &wide, negate ? &wide : (widerArm ? &wide : &empty)});
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        b.keep(b.select(later, b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("selected boolean exec implies the write mask through its selector", [&] {
        for (bool negate : {false, true}) {
            const auto [count, gone] = selectedExec(negate, false);
            if (count != 1u || !gone) return false;
        }
        return true;
    });

    passed &= run("selected boolean exec with a wider unguarded arm keeps the select", [&] {
        for (bool negate : {false, true}) {
            const auto [count, gone] = selectedExec(negate, true);
            if (count != 0u || gone) return false;
        }
        return true;
    });

    const auto rebuiltExec = [](bool mismatchedHigh) {
        Builder b;
        const auto [low, high] = b.ballotWords(b.mask(16u));
        const auto [wideLow, wideHigh] = b.ballotWords(b.mask(48u));
        auto& exec = b.threadBit(*low, *high);
        auto& later = b.threadBit(*low, mismatchedHigh ? *wideHigh : *high);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        b.keep(b.select(later, b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("an exec rebuilt from the same words implies the write mask", [&] {
        const auto [count, gone] = rebuiltExec(false);
        return count >= 1u && gone;
    });

    passed &= run("matching low mask words alone do not imply a wave64 write mask", [&] {
        const auto [count, gone] = rebuiltExec(true);
        return count == 0u && !gone;
    });

    const auto firstLaneInLoop = [](bool carriedResult) {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrBlock& entry = *b.block;
        IrBlock& loop = b.newBlock();
        entry.AddBranch(&loop);
        loop.AddBranch(&loop);
        b.block = &loop;
        auto& loopExec = b.logicalAnd(exec, b.mask(8u));
        auto& read = b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&written, &loopExec});
        if (carriedResult) {
            auto& carried = b.phi(IrType::U32, entry, old);
            carried.AddPhiOperand(&loop, &read);
            b.keep(b.select(loopExec, carried, old));
        } else {
            b.keep(b.select(loopExec, read, old));
        }
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("a loop-local first-lane result guarded in its own iteration loses the source select", [&] {
        const auto [count, gone] = firstLaneInLoop(false);
        return count == 1u && gone;
    });

    passed &= run("a first-lane result carried to another loop iteration keeps the source select", [&] {
        const auto [count, gone] = firstLaneInLoop(true);
        return count == 0u && !gone;
    });

    passed &= run("a branch condition derived from the write keeps the select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& taken = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&written, &b.constant(0u)});
        (void)b.emit(IrOpcode::Reference, IrType::Void, {&taken});
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a compare masked by the same exec must not keep the select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& compare = b.logicalAnd(exec, b.emit(IrOpcode::INotEqual32, IrType::Bool, {&written, &b.constant(0u)}));
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::U32x4, {&compare});
        b.keep(b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)}));
        return b.eliminate() == 1u && removed(written);
    });

    passed &= run("an exec rebuilt from a ballot of a narrower mask implies the write's exec", [] {
        Builder b;
        auto& exec = b.mask(48u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& later = b.ballotBit(b.logicalAnd(exec, b.mask(40u)));
        auto& next = b.select(later, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 1u && removed(written);
    });

    passed &= run("an exec rebuilt from a ballot of a wider mask keeps the select", [] {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(40u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& later = b.ballotBit(wide);
        b.keep(b.select(later, b.add(written, 2u), old));
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a select under the full wave's exec must go whatever reads it", [] {
        Builder b;
        auto& full = b.threadBit(b.constant(0xffffffffu), b.constant(0xffffffffu));
        auto& old = b.lane();
        auto& written = b.select(full, b.add(old, 1u), old);
        b.keep(written);
        return b.eliminate() != 0u && removed(written);
    });

    passed &= run("selects replaced by an immediate are counted for refolding", [] {
        const auto fullWave = [](bool immediate) {
            Builder b;
            auto& wave = b.threadBit(b.constant(0xffffffffu), b.constant(0xffffffffu));
            auto& old = b.lane();
            b.keep(b.select(wave, immediate ? b.constant(0u) : b.add(old, 1u), old));
            return MaskedSelectEliminator{}.Eliminate(b.program);
        };
        const auto unreadLanes = [](bool immediate) {
            Builder b;
            auto& exec = b.mask(16u);
            auto& old = b.lane();
            auto& written = b.select(exec, immediate ? b.constant(0u) : b.add(old, 1u), old);
            b.keep(b.select(exec, b.add(written, 2u), old));
            return MaskedSelectEliminator{}.Eliminate(b.program);
        };
        const auto fullImmediate = fullWave(true);
        const auto fullComputed = fullWave(false);
        const auto unreadImmediate = unreadLanes(true);
        const auto unreadComputed = unreadLanes(false);
        return fullImmediate.removedSelects == fullComputed.removedSelects && fullImmediate.immediateSelects == fullComputed.immediateSelects + 1u &&
               unreadImmediate.removedSelects == 1u && unreadImmediate.immediateSelects == 1u && unreadComputed.removedSelects == 1u && unreadComputed.immediateSelects == 0u;
    });

    passed &= run("a partial wave's exec is not the full wave", [] {
        Builder b;
        auto& partial = b.threadBit(b.constant(0xffffffffu), b.constant(0x0000ffffu));
        auto& old = b.lane();
        auto& written = b.select(partial, b.add(old, 1u), old);
        b.keep(written);
        return b.eliminate() == 0u && !removed(written);
    });

    const auto diamond = [](bool wideRead) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        IrBlock& head = *b.block;
        IrBlock& body = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&body);
        head.AddBranch(&merge);
        body.AddBranch(&merge);
        b.block = &body;
        auto& written = b.select(exec, b.add(old, 1u), old);
        b.block = &merge;
        auto& phi = b.program.CreateValue(IrOpcode::Phi, IrType::U32);
        merge.AppendInstruction(&phi);
        phi.AddPhiOperand(&head, &old);
        phi.AddPhiOperand(&body, &written);
        b.keep(b.select(wideRead ? wide : exec, b.add(phi, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("a write merged by a phi and read under its own exec must lose its select", [&] {
        const auto [count, gone] = diamond(false);
        return count == 1u && gone;
    });

    passed &= run("a write merged by a phi and read under the wider exec must keep its select", [&] {
        const auto [count, gone] = diamond(true);
        return count == 0u && !gone;
    });

    const auto mergedExec = [](bool wideBranch, bool loopMerge) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(32u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrBlock& head = *b.block;
        IrBlock& body = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&body);
        head.AddBranch(&merge);
        body.AddBranch(&merge);
        b.block = &body;
        auto& killed = b.logicalAnd(wideBranch ? wide : exec, b.mask(16u));
        auto& phi = b.program.CreateValue(IrOpcode::Phi, IrType::Bool);
        merge.AppendInstruction(&phi);
        phi.AddPhiOperand(&head, &exec);
        phi.AddPhiOperand(&body, &killed);
        if (loopMerge) {
            IrBlock& exit = b.newBlock();
            merge.AddBranch(&merge);
            merge.AddBranch(&exit);
            phi.AddPhiOperand(&merge, &phi);
            b.block = &exit;
        } else {
            b.block = &merge;
        }
        b.keep(b.select(phi, b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("an exec merged by a phi whose every incoming exec implies the write's exec drops the select", [&] {
        const auto [count, gone] = mergedExec(false, false);
        return count == 1u && gone;
    });

    passed &= run("an exec merged by a phi with a wider incoming exec keeps the select", [&] {
        const auto [count, gone] = mergedExec(true, false);
        return count == 0u && !gone;
    });

    passed &= run("an exec carried around a loop whose every incoming exec implies the write's exec drops the select", [&] {
        const auto [count, gone] = mergedExec(false, true);
        return count == 1u && gone;
    });

    passed &= run("an exec carried around a loop with a wider incoming exec keeps the select", [&] {
        const auto [count, gone] = mergedExec(true, true);
        return count == 0u && !gone;
    });

    const auto mergedWords = [](bool wideBranch) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(40u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& saved = b.emit(IrOpcode::Ballot, IrType::U32x4, {&exec});
        auto& savedLow = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&saved, &b.constant(0u)});
        auto& savedHigh = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&saved, &b.constant(1u)});
        IrBlock& head = *b.block;
        IrBlock& body = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&body);
        head.AddBranch(&merge);
        body.AddBranch(&merge);
        b.block = &body;
        auto& survived = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.logicalAnd(wideBranch ? wide : exec, b.mask(24u))});
        auto& survivedLow = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&survived, &b.constant(0u)});
        auto& survivedHigh = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&survived, &b.constant(1u)});
        auto& low = b.program.CreateValue(IrOpcode::Phi, IrType::U32);
        auto& high = b.program.CreateValue(IrOpcode::Phi, IrType::U32);
        merge.AppendInstruction(&low);
        merge.AppendInstruction(&high);
        low.AddPhiOperand(&head, &savedLow);
        low.AddPhiOperand(&body, &survivedLow);
        high.AddPhiOperand(&head, &savedHigh);
        high.AddPhiOperand(&body, &survivedHigh);
        b.block = &merge;
        b.keep(b.select(b.threadBit(low, high), b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("an exec rebuilt from mask words merged by phis implies the write's exec", [&] {
        const auto [count, gone] = mergedWords(false);
        return count == 1u && gone;
    });

    passed &= run("an exec rebuilt from merged mask words with a wider incoming ballot keeps the select", [&] {
        const auto [count, gone] = mergedWords(true);
        return count == 0u && !gone;
    });

    const auto chained = [](bool wideRoot, std::uint32_t kills) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(32u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrValue* later = wideRoot ? &wide : &exec;
        for (std::uint32_t kill = 0; kill < kills; ++kill) later = &b.logicalAnd(*later, b.mask(31u - kill % 24u));
        b.keep(b.select(*later, b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("an exec narrowed by a long chain of kills still implies the write's exec", [&] {
        const auto [count, gone] = chained(false, 24u);
        return count == 1u && gone;
    });

    passed &= run("a long chain of kills rooted at a wider exec keeps the select", [&] {
        const auto [count, gone] = chained(true, 24u);
        return count == 0u && !gone;
    });

    passed &= run("an exec narrowed by hundreds of kills still implies the write's exec", [&] {
        const auto [count, gone] = chained(false, 300u);
        return count == 1u && gone;
    });

    passed &= run("hundreds of kills rooted at a wider exec keep the select", [&] {
        const auto [count, gone] = chained(true, 300u);
        return count == 0u && !gone;
    });

    passed &= run("an intra-block write in a loop read only under its own exec loses its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        IrBlock& head = *b.block;
        IrBlock& loop = b.newBlock();
        IrBlock& exit = b.newBlock();
        head.AddBranch(&loop);
        loop.AddBranch(&loop);
        loop.AddBranch(&exit);
        b.block = &loop;
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& next = b.select(exec, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 1u && removed(written) && !removed(next);
    });

    passed &= run("a write in a loop carried through a phi must keep its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        IrBlock& head = *b.block;
        IrBlock& loop = b.newBlock();
        IrBlock& exit = b.newBlock();
        head.AddBranch(&loop);
        loop.AddBranch(&loop);
        loop.AddBranch(&exit);
        b.block = &loop;
        auto& carried = b.phi(IrType::U32, head, old);
        auto& written = b.select(exec, b.add(carried, 1u), carried);
        carried.AddPhiOperand(&loop, &written);
        auto& next = b.select(exec, b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a write in a loop read in another block must keep its select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        IrBlock& head = *b.block;
        IrBlock& loop = b.newBlock();
        IrBlock& exit = b.newBlock();
        head.AddBranch(&loop);
        loop.AddBranch(&loop);
        loop.AddBranch(&exit);
        b.block = &loop;
        auto& written = b.select(exec, b.add(old, 1u), old);
        b.block = &exit;
        b.keep(b.select(exec, b.add(written, 2u), old));
        return b.eliminate() == 0u && !removed(written);
    });

    const auto laterLoop = [](bool wideRead) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrBlock& head = *b.block;
        IrBlock& loop = b.newBlock();
        head.AddBranch(&loop);
        loop.AddBranch(&loop);
        b.block = &loop;
        b.keep(b.select(wideRead ? wide : exec, b.add(written, 2u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("a write read inside a later loop under its own exec loses its select", [&] {
        const auto [count, gone] = laterLoop(false);
        return count == 1u && gone;
    });

    passed &= run("a write read inside a later loop under a wider exec keeps its select", [&] {
        const auto [count, gone] = laterLoop(true);
        return count == 0u && !gone;
    });

    enum class Latch { Narrowed, Revived };
    const auto carried = [](Latch latch, bool readInside) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(40u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        const auto [savedLow, savedHigh] = b.ballotWords(exec);
        IrBlock& entry = *b.block;
        IrBlock& header = b.newBlock();
        IrBlock& exit = b.newBlock();
        entry.AddBranch(&header);
        header.AddBranch(&header);
        header.AddBranch(&exit);
        b.block = &header;
        auto& low = b.phi(IrType::U32, entry, *savedLow);
        auto& high = b.phi(IrType::U32, entry, *savedHigh);
        auto& value = b.phi(IrType::U32, entry, written);
        auto& loopExec = b.threadBit(low, high);
        auto& next = b.select(loopExec, b.add(value, 2u), value);
        if (readInside) b.keep(b.select(loopExec, b.add(value, 3u), old));
        if (latch == Latch::Narrowed) {
            const auto [stayLow, stayHigh] = b.ballotWords(b.mask(24u));
            low.AddPhiOperand(&header, &b.wordAnd(low, *stayLow));
            high.AddPhiOperand(&header, &b.wordAnd(high, *stayHigh));
        } else {
            const auto [revivedLow, revivedHigh] = b.ballotWords(wide);
            low.AddPhiOperand(&header, revivedLow);
            high.AddPhiOperand(&header, revivedHigh);
        }
        value.AddPhiOperand(&header, &next);
        b.block = &exit;
        b.keep(b.select(b.threadBit(*savedLow, *savedHigh), b.add(value, 4u), old));
        return std::pair{b.eliminate(), removed(written)};
    };

    passed &= run("a write carried through a loop whose exec is saved, narrowed and restored loses its select", [&] {
        const auto [count, gone] = carried(Latch::Narrowed, false);
        return count == 1u && gone;
    });

    passed &= run("a write read inside a loop under the loop's narrowed exec loses its select", [&] {
        const auto [count, gone] = carried(Latch::Narrowed, true);
        return count == 1u && gone;
    });

    passed &= run("a lane that becomes active again inside a loop and reads the write keeps the select", [&] {
        const auto [count, gone] = carried(Latch::Revived, true);
        return count == 0u && !gone;
    });

    passed &= run("a lane that becomes active again inside a loop but never reads the write lets the select go", [&] {
        const auto [count, gone] = carried(Latch::Revived, false);
        return count == 1u && gone;
    });

    passed &= run("an exec proven only by assuming a loop phi is forgotten once that phi turns out wider", [] {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(40u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        const auto [savedLow, savedHigh] = b.ballotWords(exec);
        IrBlock& entry = *b.block;
        IrBlock& header = b.newBlock();
        IrBlock& kill = b.newBlock();
        IrBlock& revive = b.newBlock();
        IrBlock& latch = b.newBlock();
        IrBlock& exit = b.newBlock();
        entry.AddBranch(&header);
        header.AddBranch(&kill);
        header.AddBranch(&revive);
        kill.AddBranch(&latch);
        revive.AddBranch(&latch);
        latch.AddBranch(&header);
        latch.AddBranch(&exit);
        b.block = &header;
        auto& low = b.phi(IrType::U32, entry, *savedLow);
        auto& high = b.phi(IrType::U32, entry, *savedHigh);
        (void)b.select(b.threadBit(low, high), written, old);
        b.block = &kill;
        const auto [stayLow, stayHigh] = b.ballotWords(b.mask(24u));
        auto& killedLow = b.wordAnd(low, *stayLow);
        auto& killedHigh = b.wordAnd(high, *stayHigh);
        b.keep(b.select(b.threadBit(killedLow, killedHigh), written, old));
        b.block = &revive;
        const auto [revivedLow, revivedHigh] = b.ballotWords(wide);
        b.block = &latch;
        auto& mergedLow = b.phi(IrType::U32, kill, killedLow);
        auto& mergedHigh = b.phi(IrType::U32, kill, killedHigh);
        mergedLow.AddPhiOperand(&revive, revivedLow);
        mergedHigh.AddPhiOperand(&revive, revivedHigh);
        low.AddPhiOperand(&latch, &mergedLow);
        high.AddPhiOperand(&latch, &mergedHigh);
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a write mask computed inside an earlier loop does not let that loop's phis stand for it", [] {
        Builder b;
        auto& old = b.lane();
        IrBlock& entry = *b.block;
        IrBlock& header = b.newBlock();
        IrBlock& exit = b.newBlock();
        entry.AddBranch(&header);
        header.AddBranch(&header);
        header.AddBranch(&exit);
        b.block = &header;
        auto& low = b.phi(IrType::U32, entry, b.constant(0u));
        auto& high = b.phi(IrType::U32, entry, b.constant(0u));
        auto& bound = b.phi(IrType::U32, entry, b.constant(64u));
        auto& exec = b.emit(IrOpcode::ULessThan32, IrType::Bool, {&b.lane(), &bound});
        const auto [stayLow, stayHigh] = b.ballotWords(exec);
        low.AddPhiOperand(&header, stayLow);
        high.AddPhiOperand(&header, stayHigh);
        bound.AddPhiOperand(&header, &b.emit(IrOpcode::ISub32, IrType::U32, {&bound, &b.constant(8u)}));
        b.block = &exit;
        auto& written = b.select(exec, b.add(old, 1u), old);
        b.keep(b.select(b.threadBit(low, high), b.add(written, 2u), old));
        return b.eliminate() == 0u && !removed(written);
    });

    const auto wholeQuads = [](Builder& b, IrValue& live) -> IrValue& {
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::U32x4, {&live});
        auto& allLow = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& allHigh = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& low = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)}), &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&allLow, &b.constant(0u)})});
        auto& high = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(1u)}), &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&allHigh, &b.constant(1u)})});
        auto& wqm = b.emit(IrOpcode::WqmU64, IrType::U64, {&b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {&low, &high})});
        return b.threadBit(b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(0u)}), b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(1u)}));
    };

    const auto sample = [&](IrShaderStage stage, std::uint32_t sampleFlags, IrOpcode opcode = IrOpcode::ImageSampleRaw, bool wholeQuadExec = false) {
        Builder b;
        b.program.Resources().stage = stage;
        MemoryInfo memory;
        memory.kind = ResourceKind::Image;
        memory.imageSampleFlags = sampleFlags;
        b.program.Resources().memoryInfo.push_back(memory);
        auto& live = stage == IrShaderStage::Compute ? b.threadBit(b.constant(0x55555555u), b.constant(0x55555555u)) : b.mask(16u);
        auto& exec = wholeQuadExec ? wholeQuads(b, live) : live;
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&written, &old});
        auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
        auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
        MemoryFlags flags{0u, 0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& sampled = b.emit(opcode, IrType::U32x4, {&image, &sampler, &address}, bits);
        b.keep(b.select(exec, b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&sampled, &b.constant(0u)}), old));
        b.eliminate();
        return removed(written);
    };

    passed &= run("a vertex message emitted as void is replay-safe", [&] { return messageSafety(IrShaderStage::Vertex); });
    passed &= run("pixel message classification remains unchanged", [&] { return !messageSafety(IrShaderStage::Pixel); });
    passed &= run("compute message classification remains unchanged", [&] { return !messageSafety(IrShaderStage::Compute); });
    passed &= run("a message with operands is refused", [&] { return !messageSafety(IrShaderStage::Vertex, true); });
    passed &= run("mesh allocation remains refused", [&] { return !messageSafety(IrShaderStage::Vertex, false, true); });

    passed &= run("guard implication preserves a mask within its whole-quad expansion", [&] {
        Builder b;
        auto& live = b.mask(16u);
        auto& quads = wholeQuads(b, live);
        return GuardImplies(b.program, &live, &quads) && !GuardImplies(b.program, &quads, &live);
    });

    passed &= run("guard implication intersects both paths through a phi", [&] {
        Builder b;
        auto& entry = *b.block;
        auto& live = b.mask(16u);
        auto& quads = wholeQuads(b, live);
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        b.block = &merge;
        auto& subset = b.phi(IrType::Bool, left, live);
        subset.AddPhiOperand(&right, &b.logicalAnd(live, b.mask(8u)));
        auto& wider = b.phi(IrType::Bool, left, live);
        wider.AddPhiOperand(&right, &b.truth());
        return GuardImplies(b.program, &subset, &quads) && !GuardImplies(b.program, &wider, &quads);
    });

    passed &= run("guard implication handles whole-quad masks intersected with own active ballots", [&] {
        Builder b;
        auto& live = b.mask(16u);
        const auto [low, high] = b.ballotWords(live);
        auto& wqm = b.emit(IrOpcode::WqmU64, IrType::U64, {&b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {low, high})});
        auto& wideLow = b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(0u)});
        auto& wideHigh = b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(1u)});
        const auto [allLow, allHigh] = b.ballotWords(b.truth());
        auto& guard = b.threadBit(b.wordAnd(wideLow, *allLow), b.wordAnd(*allHigh, wideHigh));
        auto& narrower = b.logicalAnd(live, b.mask(8u));
        return GuardImplies(b.program, &live, &guard) && GuardImplies(b.program, &narrower, &guard) && !GuardImplies(b.program, &guard, &live);
    });

    passed &= run("a paired mask phi with a wider incoming arm does not imply a narrower write mask", [] {
        Builder b;
        auto& entry = *b.block;
        auto& live = b.mask(16u);
        const auto [low, high] = b.ballotWords(live);
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        b.block = &merge;
        auto& lowPhi = b.phi(IrType::U32, left, *low);
        lowPhi.AddPhiOperand(&right, &b.constant(0xffffffffu));
        auto& highPhi = b.phi(IrType::U32, left, *high);
        highPhi.AddPhiOperand(&right, &b.constant(0xffffffffu));
        auto& merged = b.threadBit(lowPhi, highPhi);
        return !GuardImplies(b.program, &merged, &live);
    });

    passed &= run("a reconverged active ballot dominates a later mask observation", [] {
        Builder b;
        auto& entry = *b.block;
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        auto& exit = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        merge.AddBranch(&exit);
        b.block = &merge;
        auto& active = b.ballotBit(b.truth());
        b.block = &exit;
        auto& observed = b.mask(16u);
        return GuardImplies(b.program, &observed, &active);
    });

    passed &= run("an active ballot from one branch does not dominate a merged observation", [] {
        Builder b;
        auto& entry = *b.block;
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        b.block = &left;
        auto& active = b.ballotBit(b.truth());
        b.block = &merge;
        auto& observed = b.mask(16u);
        return !GuardImplies(b.program, &observed, &active);
    });

    passed &= run("a later ballot in a reconverged block cannot justify an earlier observation", [] {
        Builder b;
        auto& entry = *b.block;
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        b.block = &merge;
        auto& observed = b.mask(16u);
        auto& active = b.ballotBit(b.truth());
        return !GuardImplies(b.program, &observed, &active);
    });

    passed &= run("guard implication refuses a loop-carried condition", [] {
        Builder b;
        auto& entry = *b.block;
        auto& header = b.newBlock();
        entry.AddBranch(&header);
        header.AddBranch(&header);
        b.block = &header;
        auto& condition = b.mask(8u);
        auto& consequence = b.mask(16u);
        return !GuardImplies(b.program, &condition, &consequence);
    });

    passed &= run("stencil replay refuses neighbor-lane operations even without LDS storage", [] {
        for (const auto opcode : {IrOpcode::PermuteU32, IrOpcode::BpermuteU32, IrOpcode::SwizzleU32, IrOpcode::ReadLane, IrOpcode::ReadFirstLane, IrOpcode::DppMoveU32, IrOpcode::DppUpdateU32, IrOpcode::Permlane16U32, IrOpcode::WqmU64}) {
            Builder b;
            b.emit(opcode, IrType::U32, {});
            if (StencilReplaySafe(b.program)) return false;
        }
        return true;
    });

    const auto scalarRead = [](Builder& b, ResourceKind kind) -> IrValue& {
        MemoryInfo memory{};
        memory.kind = kind;
        MemoryFlags flags{static_cast<std::uint32_t>(b.program.Resources().memoryInfo.size()), 0u};
        b.program.Resources().memoryInfo.push_back(memory);
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& base = b.emit(IrOpcode::GetUserData, IrType::U32, {&b.constant(0u)});
        auto& resource = b.emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&base, &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        return b.emit(IrOpcode::ReadConstBuffer, IrType::U32, {&resource, &b.constant(0u)}, bits);
    };

    const auto firstLaneOf = [](Builder& b, IrValue& source) {
        auto& divisor = b.emit(IrOpcode::FPRecip32, IrType::F32, {&b.emit(IrOpcode::ConvertF32U32, IrType::F32, {&source})});
        auto& quotient = b.emit(IrOpcode::ConvertU32F32, IrType::U32, {&divisor});
        b.keep(b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&quotient, &b.truth()}));
        return StencilReplaySafe(b.program);
    };

    passed &= run("stencil replay admits a first-lane read of a wave-uniform scalar value", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        return firstLaneOf(b, b.add(scalarRead(b, ResourceKind::ScalarBuffer), 1u));
    });

    passed &= run("stencil replay refuses first-lane reads of lane-varying values", [&] {
        Builder lane;
        lane.program.Resources().stage = IrShaderStage::Pixel;
        if (firstLaneOf(lane, lane.add(lane.lane(), 1u))) return false;
        Builder vector;
        vector.program.Resources().stage = IrShaderStage::Pixel;
        if (firstLaneOf(vector, scalarRead(vector, ResourceKind::Buffer))) return false;
        Builder pixel;
        pixel.program.Resources().stage = IrShaderStage::Pixel;
        auto& coordinate = pixel.emit(IrOpcode::GetBuiltin, IrType::U32, {&pixel.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &pixel.constant(0u)});
        if (firstLaneOf(pixel, pixel.emit(IrOpcode::IAdd32, IrType::U32, {&scalarRead(pixel, ResourceKind::ScalarBuffer), &coordinate}))) return false;
        Builder other;
        other.program.Resources().stage = IrShaderStage::Pixel;
        other.keep(other.emit(IrOpcode::ReadLane, IrType::U32, {&scalarRead(other, ResourceKind::ScalarBuffer), &other.constant(0u)}));
        return !StencilReplaySafe(other.program);
    });

    const auto exportUnder = [](Builder& b, IrValue& guard, bool stencil, bool live) {
        ExportInfo info{};
        info.kind = stencil ? ExportTargetKind::MrtZ : ExportTargetKind::Mrt;
        info.en = stencil ? 2u : 15u;
        info.vm = live;
        ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
        b.program.Metadata().exportInfo.push_back(info);
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& zero = b.constant(0u);
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &zero, &zero, &zero});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, bits);
    };

    const auto pixelPredicate = [](Builder& b) -> IrValue& {
        auto& value = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &b.constant(0u)});
        return b.emit(IrOpcode::INotEqual32, IrType::Bool, {&value, &b.constant(0u)});
    };

    const auto helperPredicate = [](Builder& b, bool helper) -> IrValue& {
        auto& value = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
        return b.emit(helper ? IrOpcode::INotEqual32 : IrOpcode::IEqual32, IrType::Bool, {&value, &b.constant(0u)});
    };

    const auto stencilByMask = [](Builder& b, IrValue& mask) {
        auto& zero = b.constant(0u);
        auto& reference = b.select(mask, zero, b.constant(255u));
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
        b.program.Metadata().exportInfo.push_back(info);
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &reference, &zero, &zero});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
    };

    passed &= run("finite stencil references selected by an undefined value cannot be replayed", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& undefined = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& zero = b.constant(0u);
        auto& reference = b.select(undefined, zero, b.constant(255u));
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &reference, &zero, &zero});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        return StencilReferenceValues(b.program) == std::vector<std::uint32_t>{0u, 255u} && !StencilReplaySafe(b.program);
    });

    passed &= run("an unprovable stencil reference replays every eight-bit value", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& zero = b.constant(0u);
        auto& reference = b.emit(IrOpcode::UndefU32, IrType::U32, {});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &reference, &zero, &zero});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        const auto values = StencilReferenceValues(b.program);
        return values.size() == 256u && values.front() == 0u && values.back() == 255u;
    });

    passed &= run("a proven stencil reference replays its eight-bit value", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& zero = b.constant(0u);
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &b.constant(300u), &zero, &zero});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        return StencilReferenceValues(b.program) == std::vector<std::uint32_t>{44u};
    });

    passed &= run("a vector select preserves finite stencil reference choices", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& first = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(10u), &b.constant(3u), &b.constant(12u), &b.constant(13u)});
        auto& second = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(20u), &b.constant(9u), &b.constant(22u), &b.constant(23u)});
        auto& value = b.emit(IrOpcode::Select, IrType::U32x4, {&condition, &first, &second});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        return StencilReferenceValues(b.program) == std::vector<std::uint32_t>{3u, 9u};
    });

    passed &= run("an unknown vector-select stencil arm replays every eight-bit reference", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& known = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(7u), &b.constant(2u), &b.constant(3u)});
        auto& unknown = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& value = b.emit(IrOpcode::Select, IrType::U32x4, {&condition, &known, &unknown});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        const auto values = StencilReferenceValues(b.program);
        return values.size() == 256u && values.front() == 0u && values.back() == 255u;
    });

    passed &= run("a negated export guard discards an unreachable stencil select arm", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& unknown = b.emit(IrOpcode::UndefU32, IrType::U32, {});
        auto& selected = b.select(condition, unknown, b.constant(44u));
        auto& zero = b.constant(0u);
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &selected, &zero, &zero});
        auto& active = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&condition});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &active}, bits);
        return StencilReferenceValues(b.program) == std::vector<std::uint32_t>{44u};
    });

    passed &= run("an unrelated export guard keeps unknown stencil select arms conservative", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& active = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
        auto& unknown = b.emit(IrOpcode::UndefU32, IrType::U32, {});
        auto& selected = b.select(condition, unknown, b.constant(44u));
        auto& zero = b.constant(0u);
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, &selected, &zero, &zero});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &active}, bits);
        const auto values = StencilReferenceValues(b.program);
        return values.size() == 256u && values.front() == 0u && values.back() == 255u;
    });

    passed &= run("stencil value limits apply after extracting the exported byte", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto* reference = &b.constant(7u << 8u);
        for (std::uint32_t index = 1u; index < 17u; ++index) {
            auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
            reference = &b.select(condition, *reference, b.constant((index << 16u) | (7u << 8u)));
        }
        auto& zero = b.constant(0u);
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, reference, &zero, &zero});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        return StencilReferenceValues(b.program, 8u) == std::vector<std::uint32_t>{7u};
    });

    passed &= run("more than sixteen extracted stencil bytes retain the conservative fallback", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto* reference = &b.constant(0u);
        for (std::uint32_t index = 1u; index < 17u; ++index) {
            auto& condition = b.emit(IrOpcode::UndefU1, IrType::Bool, {});
            reference = &b.select(condition, *reference, b.constant((index << 16u) | (index << 8u)));
        }
        auto& zero = b.constant(0u);
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&zero, reference, &zero, &zero});
        ExportInfo info{};
        info.kind = ExportTargetKind::MrtZ;
        info.en = 2u;
        info.vm = true;
        b.program.Metadata().exportInfo.push_back(info);
        ExportFlags flags{0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.truth()}, bits);
        const auto values = StencilReferenceValues(b.program, 8u);
        return values.size() == 256u && values.front() == 0u && values.back() == 255u;
    });

    passed &= run("stencil replay admits own-lane masks and their whole-quad expansion as export guards", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& quads = wholeQuads(b, b.logicalAnd(pixelPredicate(b), helperPredicate(b, false)));
        exportUnder(b, quads, true, true);
        return StencilReplaySafe(b.program);
    });

    passed &= run("helper participation cannot choose a kept lane's stencil through whole-quad expansion", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        stencilByMask(b, wholeQuads(b, helperPredicate(b, true)));
        return StencilReferenceValues(b.program) == std::vector<std::uint32_t>{0u, 255u} && !StencilReplaySafe(b.program);
    });

    passed &= run("nested active ballots do not erase helper uncertainty before whole-quad expansion", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& active = b.ballotBit(b.truth());
        stencilByMask(b, wholeQuads(b, b.logicalAnd(active, helperPredicate(b, true))));
        return !StencilReplaySafe(b.program);
    });

    passed &= run("an uncovered helper coordinate predicate cannot choose a real stencil through a ballot", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& bits = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &b.constant(0u)});
        auto& coordinate = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&bits});
        auto& boundary = b.program.CreateValue(IrOpcode::Void, IrType::F32);
        boundary.SetImmediateF32(1.0f);
        auto& predicate = b.emit(IrOpcode::FPOrdGreaterThan32, IrType::Bool, {&coordinate, &boundary});
        stencilByMask(b, wholeQuads(b, predicate));
        return !StencilReplaySafe(b.program);
    });

    passed &= run("explicit helper exclusion is preserved through nested ballot mask plumbing", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& real = b.ballotBit(helperPredicate(b, false));
        stencilByMask(b, wholeQuads(b, b.logicalAnd(real, pixelPredicate(b))));
        return StencilReplaySafe(b.program);
    });

    passed &= run("read-only BDA reads can be replayed and BDA writes cannot", [] {
        Builder b;
        b.program.Info().usesDma = true;
        if (!StencilReplaySafe(b.program)) return false;
        b.program.Info().bdaWrites = true;
        return !StencilReplaySafe(b.program);
    });

    const auto wholeQuadEval = [](Builder& b, IrValue& live) -> IrValue& {
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::U32x4, {&live});
        auto& allLow = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& allHigh = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& low = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)}), &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&allLow, &b.constant(0u)})});
        auto& high = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(1u)}), &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&allHigh, &b.constant(1u)})});
        return b.emit(IrOpcode::WqmU64, IrType::U64, {&b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {&low, &high})});
    };

    const auto splitQuads = [&](Builder& b, IrValue& live) -> IrValue& {
        auto& wqmLow = wholeQuadEval(b, live);
        auto& wqmHigh = wholeQuadEval(b, live);
        return b.threadBit(b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmLow, &b.constant(0u)}), b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmHigh, &b.constant(1u)}));
    };

    passed &= run("stencil replay pairs structurally equivalent whole-quad evaluations for split low and high words", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        exportUnder(b, splitQuads(b, b.logicalAnd(pixelPredicate(b), helperPredicate(b, false))), true, true);
        return StencilReplaySafe(b.program);
    });

    passed &= run("stencil replay refuses to pair whole-quad evaluations separated by an execution-mask change", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& live = b.logicalAnd(pixelPredicate(b), helperPredicate(b, false));
        auto& wqmLow = wholeQuadEval(b, live);
        b.emit(IrOpcode::SetExecLo, IrType::Void, {&b.constant(0xffffffffu)});
        auto& wqmHigh = wholeQuadEval(b, live);
        auto& guard = b.threadBit(b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmLow, &b.constant(0u)}), b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmHigh, &b.constant(1u)}));
        exportUnder(b, guard, true, true);
        return !StencilReplaySafe(b.program);
    });

    passed &= run("stencil replay refuses to pair whole-quad evaluations whose predicates differ only in a constant", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& helperLow = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
        auto& lowLive = b.logicalAnd(pixelPredicate(b), b.emit(IrOpcode::IEqual32, IrType::Bool, {&helperLow, &b.constant(0u)}));
        auto& wqmLow = wholeQuadEval(b, lowLive);
        auto& helperHigh = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
        auto& highLive = b.logicalAnd(pixelPredicate(b), b.emit(IrOpcode::IEqual32, IrType::Bool, {&helperHigh, &b.constant(1u)}));
        auto& wqmHigh = wholeQuadEval(b, highLive);
        auto& guard = b.threadBit(b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmLow, &b.constant(0u)}), b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmHigh, &b.constant(1u)}));
        exportUnder(b, guard, true, true);
        return !StencilReplaySafe(b.program);
    });

    const auto execCopy = [](Builder& b, IrValue& low, IrValue& high) -> IrValue& {
        auto& active = b.emit(IrOpcode::Ballot, IrType::U32x4, {&b.truth()});
        auto& lanes = b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {&b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&active, &b.constant(0u)}), &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&active, &b.constant(1u)})});
        auto& wqm = b.emit(IrOpcode::WqmU64, IrType::U64, {&lanes});
        return b.threadBit(b.wordAnd(low, b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(0u)})), b.wordAnd(high, b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(1u)})));
    };

    passed &= run("an exec copy masked by the whole-quad active lanes is a stable export guard", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        const auto [low, high] = b.ballotWords(pixelPredicate(b));
        exportUnder(b, execCopy(b, *low, *high), true, true);
        return StencilReplaySafe(b.program);
    });

    passed &= run("an exec copy does not hide helper participation in a whole-quad expansion", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        const auto [low, high] = b.ballotWords(helperPredicate(b, true));
        auto& wqm = b.emit(IrOpcode::WqmU64, IrType::U64, {&b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {low, high})});
        stencilByMask(b, execCopy(b, b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(0u)}), b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqm, &b.constant(1u)})));
        return !StencilReplaySafe(b.program);
    });

    passed &= run("only guarded read-only SRT diagnostics can be replayed", [] {
        Builder b;
        b.program.Info().usesFaultBuffer = true;
        if (StencilReplaySafe(b.program)) return false;
        b.program.Resources().guardedSrtSlots.push_back(0u);
        if (!StencilReplaySafe(b.program)) return false;
        b.program.Metadata().blockInfo.front().terminator.loopHeader = true;
        if (StencilReplaySafe(b.program)) return false;
        b.program.Metadata().blockInfo.front().terminator.loopHeader = false;
        b.emit(IrOpcode::Loop, IrType::Void, {});
        return !StencilReplaySafe(b.program);
    });

    passed &= run("guarded SRT replay refuses an unannotated control-flow cycle", [] {
        Builder b;
        b.program.Info().usesFaultBuffer = true;
        b.program.Resources().guardedSrtSlots.push_back(0u);
        auto& entry = *b.block;
        auto& cycle = b.newBlock();
        entry.AddBranch(&cycle);
        cycle.AddBranch(&cycle);
        auto& metadata = b.program.Metadata().blockInfo;
        metadata[0u].terminator.kind = TerminatorKind::Branch;
        metadata[0u].terminator.trueBlock = cycle.Id();
        metadata[1u].terminator.kind = TerminatorKind::Branch;
        metadata[1u].terminator.trueBlock = cycle.Id();
        return !StencilReplaySafe(b.program);
    });

    passed &= run("guarded SRT replay refuses missing control-flow targets", [] {
        Builder b;
        b.program.Info().usesFaultBuffer = true;
        b.program.Resources().guardedSrtSlots.push_back(0u);
        auto& term = b.program.Metadata().blockInfo.front().terminator;
        term.kind = TerminatorKind::Branch;
        term.trueBlock = 1024u;
        return !StencilReplaySafe(b.program);
    });

    passed &= run("a captured active ballot cannot provide helper texture coordinates", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& active = b.ballotBit(b.truth());
        auto& helperValue = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
        auto& helper = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&helperValue, &b.constant(0u)});
        auto& coordinate = b.select(b.logicalAnd(active, helper), b.constant(1u), b.constant(0u));
        auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&coordinate});
        auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
        auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
        b.emit(IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address});
        exportUnder(b, b.truth(), true, true);
        return !StencilReplaySafe(b.program);
    });

    const auto optionalPixelBody = [&](bool derivativeConsumer, IrOpcode observer = IrOpcode::ImageSampleRaw) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& zero = b.constant(0u);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::Branch;
        bodyInfo.terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& written = b.select(predicate, b.constant(42u), zero);
        b.block = &merge;
        auto& merged = b.phi(IrType::U32, entry, zero);
        merged.AddPhiOperand(&body, &written);
        if (derivativeConsumer) {
            auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&merged});
            auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
            auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
            b.emit(observer, IrType::U32x4, {&image, &sampler, &address});
        } else b.keep(merged);
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    const auto optionalPredicateBody = [&](bool negated) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::Branch;
        bodyInfo.terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& written = negated ? b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}) : b.ballotBit(predicate);
        b.block = &merge;
        auto& merged = b.phi(IrType::Bool, entry, predicate);
        merged.AddPhiOperand(&body, &written);
        b.keep(b.select(merged, b.constant(1u), b.constant(0u)));
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may merge a lane's own bit of the predicate's ballot with the skipped predicate", [&] { return optionalPredicateBody(false); });
    passed &= run("an optional wave body cannot merge a value that differs from the skipped predicate on inactive lanes", [&] { return !optionalPredicateBody(true); });

    enum class BodyLanes { OwnBits, SameLanes, SameLanesCovered, OtherLanes };
    const auto optionalBallotWords = [&](bool keepsActive, BodyLanes shape = BodyLanes::OwnBits) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& real = helperPredicate(b, false);
        auto& other = pixelPredicate(b);
        auto [low, high] = b.ballotWords(real);
        if (shape == BodyLanes::SameLanesCovered) {
            const auto [everyLow, everyHigh] = b.ballotWords(b.truth());
            low = &b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {low, everyLow});
            high = &b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {everyHigh, high});
        }
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::Branch;
        bodyInfo.terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& lanes = b.logicalAnd(shape == BodyLanes::OwnBits ? b.threadBit(*low, *high) : shape == BodyLanes::OtherLanes ? other : real, keepsActive ? predicate : b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}));
        const auto [takenLow, takenHigh] = b.ballotWords(lanes);
        b.block = &merge;
        auto& mergedLow = b.phi(IrType::U32, entry, *low);
        mergedLow.AddPhiOperand(&body, takenLow);
        auto& mergedHigh = b.phi(IrType::U32, entry, *high);
        mergedHigh.AddPhiOperand(&body, takenHigh);
        exportUnder(b, b.threadBit(mergedLow, mergedHigh), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may merge a ballot of the skipped lanes' own mask bits with that mask", [&] { return optionalBallotWords(false); });
    passed &= run("an optional wave body cannot merge a ballot that clears inactive lanes' mask bits", [&] { return !optionalBallotWords(true); });
    passed &= run("an optional wave body may merge a ballot of the same lanes less the body's with the skipped ballot", [&] { return optionalBallotWords(false, BodyLanes::SameLanes); });
    passed &= run("an optional wave body may merge that ballot with the skipped ballot under a mask of every lane", [&] { return optionalBallotWords(false, BodyLanes::SameLanesCovered); });
    passed &= run("an optional wave body cannot merge a ballot of the same lanes and the body's with the skipped ballot", [&] { return !optionalBallotWords(true, BodyLanes::SameLanes); });
    passed &= run("an optional wave body cannot merge a ballot of other lanes with the skipped ballot", [&] { return !optionalBallotWords(false, BodyLanes::OtherLanes); });
    passed &= run("an optional wave body preserves inactive values consumed only within a lane", [&] { return optionalPixelBody(false); });
    passed &= run("an optional wave body cannot change helper coordinates for later implicit samples", [&] { return !optionalPixelBody(true); });
    passed &= run("an optional wave body cannot change helper coordinates for LOD queries", [&] { return !optionalPixelBody(true, IrOpcode::ImageQueryLod); });

    enum class TailMismatch { Matching, ExportValue, ExportGuard, PcRange, DegeneratePc, Discard };
    const auto optionalCopiedTail = [&](TailMismatch mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& guard = predicate;
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = mismatch == TailMismatch::PcRange ? 0x210u : 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        if (mismatch != TailMismatch::DegeneratePc) {
            mergeInfo.startPc = 0x100u;
            mergeInfo.endPc = 0x108u;
        }
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        if (mismatch == TailMismatch::Discard) {
            b.emit(IrOpcode::Discard, IrType::Void, {});
        } else {
            auto& bodyValue = mismatch == TailMismatch::ExportValue ? b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(9u), &b.constant(2u), &b.constant(3u), &b.constant(4u)}) : value;
            auto& bodyGuard = mismatch == TailMismatch::ExportGuard ? b.emit(IrOpcode::LogicalNot, IrType::Bool, {&guard}) : guard;
            b.emit(IrOpcode::SetAttribute, IrType::Void, {&bodyValue, &bodyGuard}, exportBits());
        }
        b.block = &merge;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copy of the skip target's export tail with the same pc range", [&] { return optionalCopiedTail(TailMismatch::Matching); });
    passed &= run("an optional wave body cannot leave through a copied export tail whose value differs on active lanes", [&] { return !optionalCopiedTail(TailMismatch::ExportValue); });
    passed &= run("an optional wave body cannot leave through a copied export tail whose guard differs on active lanes", [&] { return !optionalCopiedTail(TailMismatch::ExportGuard); });
    passed &= run("an optional wave body cannot pair a copied tail whose pc range differs from the skip target's", [&] { return !optionalCopiedTail(TailMismatch::PcRange); });
    passed &= run("an optional wave body cannot pair a copied tail with a degenerate zero pc range", [&] { return !optionalCopiedTail(TailMismatch::DegeneratePc); });
    passed &= run("an optional wave body cannot pair a copied tail that discards instead of exporting", [&] { return !optionalCopiedTail(TailMismatch::Discard); });

    const auto optionalNestedCopiedTail = [&](bool matchingPolarity) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& anyLeft = b.truth();
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& nullValue = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        auto& nullGuard = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& bodyHead = b.newBlock();
        auto& bodyExport = b.newBlock();
        auto& bodyNull = b.newBlock();
        auto& skipHead = b.newBlock();
        auto& skipExport = b.newBlock();
        auto& skipNull = b.newBlock();
        entry.AddBranch(&bodyHead);
        entry.AddBranch(&skipHead);
        bodyHead.AddBranch(matchingPolarity ? &bodyExport : &bodyNull);
        bodyHead.AddBranch(matchingPolarity ? &bodyNull : &bodyExport);
        skipHead.AddBranch(&skipExport);
        skipHead.AddBranch(&skipNull);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = skipHead.Id();
        entryInfo.terminator.falseBlock = bodyHead.Id();
        entryInfo.condition = &condition;
        auto& bodyHeadInfo = b.program.Metadata().blockInfo[1u];
        bodyHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyHeadInfo.terminator.condition = BranchCondition::SccZero;
        bodyHeadInfo.terminator.trueBlock = (matchingPolarity ? bodyExport : bodyNull).Id();
        bodyHeadInfo.terminator.falseBlock = (matchingPolarity ? bodyNull : bodyExport).Id();
        bodyHeadInfo.condition = &anyLeft;
        bodyHeadInfo.startPc = 0x200u;
        bodyHeadInfo.endPc = 0x208u;
        auto& skipHeadInfo = b.program.Metadata().blockInfo[4u];
        skipHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        skipHeadInfo.terminator.condition = BranchCondition::SccZero;
        skipHeadInfo.terminator.trueBlock = skipExport.Id();
        skipHeadInfo.terminator.falseBlock = skipNull.Id();
        skipHeadInfo.condition = &anyLeft;
        skipHeadInfo.startPc = 0x200u;
        skipHeadInfo.endPc = 0x208u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &bodyExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &predicate}, exportBits());
        b.block = &bodyNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &nullGuard}, exportBits());
        b.block = &skipExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &predicate}, exportBits());
        b.block = &skipNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &nullGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a nested copy of the skip target's any-lane-left tail", [&] { return optionalNestedCopiedTail(true); });
    passed &= run("an optional wave body cannot pair a nested tail whose any-lane-left branch swaps export and null export polarity", [&] { return !optionalNestedCopiedTail(false); });

    const auto optionalPhiCopiedTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        const auto tag = [&](std::uint32_t id) -> IrValue& {
            auto& builtin = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
            return b.emit(IrOpcode::IEqual32, IrType::Bool, {&builtin, &b.constant(id)});
        };
        auto& mergeTag = tag(mismatch ? 5u : 1u);
        auto& otherTag = tag(2u);
        auto& bodyTag = tag(1u);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipOther = b.newBlock();
        auto& skipTail = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        merge.AddBranch(&skipOther);
        merge.AddBranch(&skipTail);
        skipOther.AddBranch(&skipTail);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& anyLeft = b.truth();
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::SccZero;
        mergeInfo.terminator.trueBlock = skipOther.Id();
        mergeInfo.terminator.falseBlock = skipTail.Id();
        mergeInfo.condition = &anyLeft;
        auto& skipOtherInfo = b.program.Metadata().blockInfo[3u];
        skipOtherInfo.terminator.kind = TerminatorKind::Branch;
        skipOtherInfo.terminator.trueBlock = skipTail.Id();
        auto& skipTailInfo = b.program.Metadata().blockInfo[4u];
        skipTailInfo.startPc = 0x100u;
        skipTailInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &skipTail;
        auto& xPhi = b.phi(IrType::Bool, merge, mergeTag);
        xPhi.AddPhiOperand(&skipOther, &otherTag);
        auto& notX = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&xPhi});
        auto& andExpr = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notX});
        auto& guardExpr = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExpr});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExpr}, exportBits());
        b.block = &body;
        auto& notXBody = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyTag});
        auto& andExprBody = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notXBody});
        auto& guardExprBody = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExprBody});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExprBody}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose skip-side phi resolves to the predecessor the copy stands for", [&] { return optionalPhiCopiedTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose skip-side phi differs on active lanes for the paired predecessor", [&] { return !optionalPhiCopiedTail(true); });

    const auto optionalEarlierSkipPhiTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        const auto tag = [&](std::uint32_t id) -> IrValue& {
            auto& builtin = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
            return b.emit(IrOpcode::IEqual32, IrType::Bool, {&builtin, &b.constant(id)});
        };
        auto& mergeTag = tag(mismatch ? 5u : 1u);
        auto& otherTag = tag(2u);
        auto& bodyTag = tag(1u);
        auto& bodyA = b.newBlock();
        auto& bodyB = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipOther = b.newBlock();
        auto& skipA = b.newBlock();
        auto& skipB = b.newBlock();
        entry.AddBranch(&bodyA);
        entry.AddBranch(&merge);
        bodyA.AddBranch(&bodyB);
        merge.AddBranch(&skipOther);
        merge.AddBranch(&skipA);
        skipOther.AddBranch(&skipA);
        skipA.AddBranch(&skipB);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = bodyA.Id();
        entryInfo.condition = &condition;
        auto& bodyAInfo = b.program.Metadata().blockInfo[1u];
        bodyAInfo.terminator.kind = TerminatorKind::Branch;
        bodyAInfo.terminator.trueBlock = bodyB.Id();
        bodyAInfo.startPc = 0x100u;
        bodyAInfo.endPc = 0x104u;
        auto& bodyBInfo = b.program.Metadata().blockInfo[2u];
        bodyBInfo.startPc = 0x200u;
        bodyBInfo.endPc = 0x208u;
        auto& anyLeft = b.truth();
        auto& mergeInfo = b.program.Metadata().blockInfo[3u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::SccZero;
        mergeInfo.terminator.trueBlock = skipOther.Id();
        mergeInfo.terminator.falseBlock = skipA.Id();
        mergeInfo.condition = &anyLeft;
        auto& skipOtherInfo = b.program.Metadata().blockInfo[4u];
        skipOtherInfo.terminator.kind = TerminatorKind::Branch;
        skipOtherInfo.terminator.trueBlock = skipA.Id();
        auto& skipAInfo = b.program.Metadata().blockInfo[5u];
        skipAInfo.terminator.kind = TerminatorKind::Branch;
        skipAInfo.terminator.trueBlock = skipB.Id();
        skipAInfo.startPc = 0x100u;
        skipAInfo.endPc = 0x104u;
        auto& skipBInfo = b.program.Metadata().blockInfo[6u];
        skipBInfo.startPc = 0x200u;
        skipBInfo.endPc = 0x208u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &skipA;
        auto& aPhi = b.phi(IrType::Bool, merge, mergeTag);
        aPhi.AddPhiOperand(&skipOther, &otherTag);
        b.block = &skipB;
        auto& notA = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&aPhi});
        auto& andExpr = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notA});
        auto& guardExpr = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExpr});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExpr}, exportBits());
        b.block = &bodyB;
        auto& notBodyTag = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyTag});
        auto& andExprBody = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notBodyTag});
        auto& guardExprBody = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExprBody});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExprBody}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose phi lives in an earlier skip block than the one currently paired", [&] { return optionalEarlierSkipPhiTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose earlier skip-block phi differs on active lanes", [&] { return !optionalEarlierSkipPhiTail(true); });

    const auto optionalRejoinedPhiCopiedTail = [&](bool matchingRange) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& tag = helperPredicate(b, false);
        auto& bodyHead = b.newBlock();
        auto& bodyCopy = b.newBlock();
        auto& bodyRejoin = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&bodyHead);
        entry.AddBranch(&merge);
        bodyHead.AddBranch(&bodyCopy);
        bodyHead.AddBranch(&bodyRejoin);
        bodyRejoin.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = bodyHead.Id();
        entryInfo.condition = &condition;
        auto& anyLeft = b.truth();
        auto& bodyHeadInfo = b.program.Metadata().blockInfo[1u];
        bodyHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyHeadInfo.terminator.condition = BranchCondition::SccZero;
        bodyHeadInfo.terminator.trueBlock = bodyCopy.Id();
        bodyHeadInfo.terminator.falseBlock = bodyRejoin.Id();
        bodyHeadInfo.condition = &anyLeft;
        bodyHeadInfo.startPc = 0x200u;
        bodyHeadInfo.endPc = 0x208u;
        auto& bodyCopyInfo = b.program.Metadata().blockInfo[2u];
        bodyCopyInfo.startPc = 0x100u;
        bodyCopyInfo.endPc = 0x108u;
        auto& bodyRejoinInfo = b.program.Metadata().blockInfo[3u];
        bodyRejoinInfo.terminator.kind = TerminatorKind::Branch;
        bodyRejoinInfo.terminator.trueBlock = merge.Id();
        bodyRejoinInfo.startPc = matchingRange ? 0x200u : 0x300u;
        bodyRejoinInfo.endPc = matchingRange ? 0x208u : 0x308u;
        auto& mergeInfo = b.program.Metadata().blockInfo[4u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &bodyCopy;
        auto& notTagBody = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&tag});
        auto& andBody = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notTagBody});
        auto& guardBody = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andBody});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardBody}, exportBits());
        b.block = &merge;
        auto& xPhi = b.phi(IrType::Bool, entry, tag);
        xPhi.AddPhiOperand(&bodyRejoin, &tag);
        auto& notX = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&xPhi});
        auto& andExpr = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notX});
        auto& guardExpr = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExpr});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExpr}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose skip-side phi resolves through a rejoining body predecessor with a matching pc range", [&] { return optionalRejoinedPhiCopiedTail(true); });
    passed &= run("an optional wave body cannot leave through a copied tail whose rejoining body predecessor has a different pc range from the copy's own predecessor", [&] { return !optionalRejoinedPhiCopiedTail(false); });

    const auto optionalEmptySkipForwardTail = [&](bool matching) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& guard = predicate;
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipFwd = b.newBlock();
        auto& skipTail = b.newBlock();
        entry.AddBranch(&merge);
        entry.AddBranch(&body);
        merge.AddBranch(&skipFwd);
        skipFwd.AddBranch(&skipTail);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.terminator.kind = TerminatorKind::Branch;
        mergeInfo.terminator.trueBlock = skipFwd.Id();
        auto& skipFwdInfo = b.program.Metadata().blockInfo[3u];
        skipFwdInfo.terminator.kind = TerminatorKind::Branch;
        skipFwdInfo.terminator.trueBlock = skipTail.Id();
        skipFwdInfo.startPc = 0x100u;
        skipFwdInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        b.block = &skipTail;
        auto& tailValue = matching ? value : b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(9u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&tailValue, &guard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose skip target forwards through an empty block before matching", [&] { return optionalEmptySkipForwardTail(true); });
    passed &= run("an optional wave body cannot leave through a copied tail whose forwarded skip target differs on active lanes", [&] { return !optionalEmptySkipForwardTail(false); });

    const auto optionalSharedSkipPredecessorTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        const auto tag = [&](std::uint32_t id) -> IrValue& {
            auto& builtin = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::HelperInvocation)), &b.constant(0u)});
            return b.emit(IrOpcode::IEqual32, IrType::Bool, {&builtin, &b.constant(id)});
        };
        auto& directTag = tag(1u);
        auto& otherTag = tag(2u);
        auto& bodyDirectTag = tag(1u);
        auto& bodyOtherTag = tag(mismatch ? 3u : 2u);
        auto& skipHead = b.newBlock();
        auto& bodyHead = b.newBlock();
        auto& bodyDirect = b.newBlock();
        auto& bodyIndirect = b.newBlock();
        auto& bodyTailA = b.newBlock();
        auto& bodyTailB = b.newBlock();
        auto& skipDirect = b.newBlock();
        auto& skipOther = b.newBlock();
        auto& skipTail = b.newBlock();
        entry.AddBranch(&skipHead);
        entry.AddBranch(&bodyHead);
        bodyHead.AddBranch(&bodyDirect);
        bodyHead.AddBranch(&bodyIndirect);
        bodyDirect.AddBranch(&bodyTailA);
        bodyIndirect.AddBranch(&bodyTailB);
        skipHead.AddBranch(&skipDirect);
        skipHead.AddBranch(&skipOther);
        skipDirect.AddBranch(&skipTail);
        skipOther.AddBranch(&skipTail);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = skipHead.Id();
        entryInfo.terminator.falseBlock = bodyHead.Id();
        entryInfo.condition = &condition;
        auto& anyLeft = b.truth();
        auto& skipHeadInfo = b.program.Metadata().blockInfo[1u];
        skipHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        skipHeadInfo.terminator.condition = BranchCondition::SccZero;
        skipHeadInfo.terminator.trueBlock = skipDirect.Id();
        skipHeadInfo.terminator.falseBlock = skipOther.Id();
        skipHeadInfo.condition = &anyLeft;
        skipHeadInfo.startPc = 0x200u;
        skipHeadInfo.endPc = 0x208u;
        auto& bodyHeadInfo = b.program.Metadata().blockInfo[2u];
        bodyHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyHeadInfo.terminator.condition = BranchCondition::SccZero;
        bodyHeadInfo.terminator.trueBlock = bodyDirect.Id();
        bodyHeadInfo.terminator.falseBlock = bodyIndirect.Id();
        bodyHeadInfo.condition = &anyLeft;
        bodyHeadInfo.startPc = 0x200u;
        bodyHeadInfo.endPc = 0x208u;
        auto& bodyDirectInfo = b.program.Metadata().blockInfo[3u];
        bodyDirectInfo.terminator.kind = TerminatorKind::Branch;
        bodyDirectInfo.terminator.trueBlock = bodyTailA.Id();
        auto& bodyIndirectInfo = b.program.Metadata().blockInfo[4u];
        bodyIndirectInfo.terminator.kind = TerminatorKind::Branch;
        bodyIndirectInfo.terminator.trueBlock = bodyTailB.Id();
        auto& skipDirectInfo = b.program.Metadata().blockInfo[7u];
        skipDirectInfo.terminator.kind = TerminatorKind::Branch;
        skipDirectInfo.terminator.trueBlock = skipTail.Id();
        auto& skipOtherInfo = b.program.Metadata().blockInfo[8u];
        skipOtherInfo.terminator.kind = TerminatorKind::Branch;
        skipOtherInfo.terminator.trueBlock = skipTail.Id();
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &skipTail;
        auto& xPhi = b.phi(IrType::Bool, skipDirect, directTag);
        xPhi.AddPhiOperand(&skipOther, &otherTag);
        auto& notX = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&xPhi});
        auto& andExpr = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notX});
        auto& guardExpr = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExpr});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExpr}, exportBits());
        b.block = &bodyTailA;
        auto& notBodyDirectTag = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyDirectTag});
        auto& andExprA = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notBodyDirectTag});
        auto& guardExprA = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExprA});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExprA}, exportBits());
        b.block = &bodyTailB;
        auto& notBodyOtherTag = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyOtherTag});
        auto& andExprB = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&predicate, &notBodyOtherTag});
        auto& guardExprB = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&andExprB});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guardExprB}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through copied tails whose skip block is reached directly on one path and through another predecessor on the other", [&] { return optionalSharedSkipPredecessorTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose own path's predecessor value differs on active lanes", [&] { return !optionalSharedSkipPredecessorTail(true); });

    enum class AnyLaneTail { InactiveZero, InactiveDiffer, ActiveDiffer };
    const auto optionalAnyLaneLeftBallotTail = [&](AnyLaneTail shape) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& nullValue = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        auto& falseGuard = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        falseGuard.SetImmediateBool(false);
        IrValue* leftArg = nullptr;
        IrValue* rightArg = nullptr;
        if (shape == AnyLaneTail::InactiveZero) {
            auto& y1 = b.logicalAnd(predicate, falseGuard);
            auto& notY1 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y1});
            leftArg = &b.logicalAnd(predicate, notY1);
            auto& y2 = b.logicalAnd(predicate, falseGuard);
            auto& notY2 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y2});
            rightArg = &b.logicalAnd(predicate, notY2);
        } else if (shape == AnyLaneTail::ActiveDiffer) {
            auto& y1 = b.logicalAnd(predicate, helperPredicate(b, false));
            auto& notY1 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y1});
            leftArg = &b.logicalAnd(predicate, notY1);
            auto& y2 = b.logicalAnd(predicate, pixelPredicate(b));
            auto& notY2 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y2});
            rightArg = &b.logicalAnd(predicate, notY2);
        } else {
            auto& lanesX = helperPredicate(b, false);
            auto& y1 = b.ballotBit(predicate);
            auto& notY1 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y1});
            leftArg = &b.logicalAnd(lanesX, notY1);
            auto& y2 = b.logicalAnd(predicate, helperPredicate(b, false));
            auto& notY2 = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&y2});
            rightArg = &b.logicalAnd(lanesX, notY2);
        }
        const auto [bodyLow, bodyHigh] = b.ballotWords(*leftArg);
        const auto [skipLow, skipHigh] = b.ballotWords(*rightArg);
        auto& bodyOr = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {bodyLow, bodyHigh});
        auto& bodyAnyLeft = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&bodyOr, &b.constant(0u)});
        auto& skipOr = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {skipLow, skipHigh});
        auto& skipAnyLeft = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&skipOr, &b.constant(0u)});
        auto& bodyHead = b.newBlock();
        auto& bodyExport = b.newBlock();
        auto& bodyNull = b.newBlock();
        auto& skipHead = b.newBlock();
        auto& skipExport = b.newBlock();
        auto& skipNull = b.newBlock();
        entry.AddBranch(&bodyHead);
        entry.AddBranch(&skipHead);
        bodyHead.AddBranch(&bodyExport);
        bodyHead.AddBranch(&bodyNull);
        skipHead.AddBranch(&skipExport);
        skipHead.AddBranch(&skipNull);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = skipHead.Id();
        entryInfo.terminator.falseBlock = bodyHead.Id();
        entryInfo.condition = &condition;
        auto& bodyHeadInfo = b.program.Metadata().blockInfo[1u];
        bodyHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyHeadInfo.terminator.condition = BranchCondition::SccZero;
        bodyHeadInfo.terminator.trueBlock = bodyExport.Id();
        bodyHeadInfo.terminator.falseBlock = bodyNull.Id();
        bodyHeadInfo.condition = &bodyAnyLeft;
        bodyHeadInfo.startPc = 0x200u;
        bodyHeadInfo.endPc = 0x208u;
        auto& skipHeadInfo = b.program.Metadata().blockInfo[4u];
        skipHeadInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        skipHeadInfo.terminator.condition = BranchCondition::SccZero;
        skipHeadInfo.terminator.trueBlock = skipExport.Id();
        skipHeadInfo.terminator.falseBlock = skipNull.Id();
        skipHeadInfo.condition = &skipAnyLeft;
        skipHeadInfo.startPc = 0x200u;
        skipHeadInfo.endPc = 0x208u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &bodyExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, leftArg}, exportBits());
        b.block = &bodyNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &falseGuard}, exportBits());
        b.block = &skipExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, rightArg}, exportBits());
        b.block = &skipNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &falseGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a nested tail whose any-lane-left ballots are both provably zero on inactive lanes", [&] { return optionalAnyLaneLeftBallotTail(AnyLaneTail::InactiveZero); });
    passed &= run("an optional wave body cannot leave through a nested tail whose any-lane-left ballots differ on an inactive lane that is not provably zero", [&] { return !optionalAnyLaneLeftBallotTail(AnyLaneTail::InactiveDiffer); });
    passed &= run("an optional wave body cannot leave through a nested tail whose any-lane-left ballots are zero on inactive lanes but differ on an active lane", [&] { return !optionalAnyLaneLeftBallotTail(AnyLaneTail::ActiveDiffer); });

    const auto optionalOwnBitBallotTail = [&](bool sameLanes) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& lanesX = helperPredicate(b, false);
        auto& lanesY = pixelPredicate(b);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        auto& bodyExcluded = b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}));
        const auto [bodyLow, bodyHigh] = b.ballotWords(bodyExcluded);
        auto& bodyGuard = b.threadBit(*bodyLow, *bodyHigh);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &bodyGuard}, exportBits());
        b.block = &merge;
        auto& mergeExcluded = b.logicalAnd(sameLanes ? lanesX : lanesY, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}));
        const auto [mergeLow, mergeHigh] = b.ballotWords(mergeExcluded);
        auto& mergeGuard = b.threadBit(*mergeLow, *mergeHigh);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &mergeGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose own-bit export guard is another ballot of the same excluded lanes", [&] { return optionalOwnBitBallotTail(true); });
    passed &= run("an optional wave body cannot leave through a copied tail whose own-bit export guard ballots lanes that differ on active lanes", [&] { return !optionalOwnBitBallotTail(false); });

    passed &= run("an optional wave body may leave through a copied tail whose own-bit export guard resolves a ballot through a skip-side phi", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& lanesX = helperPredicate(b, false);
        const auto bodyLowHigh = b.ballotWords(b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate})));
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipOther = b.newBlock();
        auto& skipTail = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        merge.AddBranch(&skipOther);
        merge.AddBranch(&skipTail);
        skipOther.AddBranch(&skipTail);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& anyLeft = b.truth();
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::SccZero;
        mergeInfo.terminator.trueBlock = skipOther.Id();
        mergeInfo.terminator.falseBlock = skipTail.Id();
        mergeInfo.condition = &anyLeft;
        auto& skipOtherInfo = b.program.Metadata().blockInfo[3u];
        skipOtherInfo.terminator.kind = TerminatorKind::Branch;
        skipOtherInfo.terminator.trueBlock = skipTail.Id();
        auto& skipTailInfo = b.program.Metadata().blockInfo[4u];
        skipTailInfo.startPc = 0x100u;
        skipTailInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        auto& bodyGuard = b.threadBit(*bodyLowHigh.first, *bodyLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &bodyGuard}, exportBits());
        b.block = &skipOther;
        auto& otherExcluded = b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}));
        const auto [otherLow, otherHigh] = b.ballotWords(otherExcluded);
        b.block = &skipTail;
        auto& lowPhi = b.phi(IrType::U32, merge, b.constant(0u));
        lowPhi.AddPhiOperand(&skipOther, otherLow);
        auto& highPhi = b.phi(IrType::U32, merge, b.constant(0u));
        highPhi.AddPhiOperand(&skipOther, otherHigh);
        auto& tailGuard = b.threadBit(lowPhi, highPhi);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &tailGuard}, exportBits());
        return StencilReplaySafe(b.program);
    });

    const auto optionalClearedLaneMaskTail = [&](bool keepsActiveLanes) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& lanesX = helperPredicate(b, false);
        auto& lanesY = pixelPredicate(b);
        const auto bodyLowHigh = keepsActiveLanes ? b.ballotWords(lanesX) : b.ballotWords(b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate})));
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipOther = b.newBlock();
        auto& skipTail = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        merge.AddBranch(&skipOther);
        merge.AddBranch(&skipTail);
        skipOther.AddBranch(&skipTail);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& anyLeft = b.truth();
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::SccZero;
        mergeInfo.terminator.trueBlock = skipOther.Id();
        mergeInfo.terminator.falseBlock = skipTail.Id();
        mergeInfo.condition = &anyLeft;
        auto& skipOtherInfo = b.program.Metadata().blockInfo[3u];
        skipOtherInfo.terminator.kind = TerminatorKind::Branch;
        skipOtherInfo.terminator.trueBlock = skipTail.Id();
        auto& skipTailInfo = b.program.Metadata().blockInfo[4u];
        skipTailInfo.startPc = 0x100u;
        skipTailInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        auto& bodyGuard = b.threadBit(*bodyLowHigh.first, *bodyLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &bodyGuard}, exportBits());
        b.block = &skipOther;
        const auto [lanesLow, lanesHigh] = b.ballotWords(keepsActiveLanes ? lanesY : lanesX);
        const auto [clearedLow, clearedHigh] = b.ballotWords(b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate}));
        auto& andLow = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {lanesLow, clearedLow});
        auto& andHigh = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {lanesHigh, clearedHigh});
        b.block = &skipTail;
        auto& lowPhi = b.phi(IrType::U32, merge, b.constant(0u));
        lowPhi.AddPhiOperand(&skipOther, &andLow);
        auto& highPhi = b.phi(IrType::U32, merge, b.constant(0u));
        highPhi.AddPhiOperand(&skipOther, &andHigh);
        auto& tailGuard = b.threadBit(lowPhi, highPhi);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &tailGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose own-bit mask words are an and of the lanes and the cleared-lane ballot", [&] { return optionalClearedLaneMaskTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose cleared-lane and keeps other active lanes' mask bits", [&] { return !optionalClearedLaneMaskTail(true); });

    const auto optionalExclusionLanesTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& lanesX = helperPredicate(b, false);
        auto& ownPredicateBit = b.ballotBit(predicate);
        auto& excluded = b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&ownPredicateBit}));
        auto& lanes = mismatch ? b.logicalAnd(lanesX, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&b.mask(8u)})) : lanesX;
        const auto bodyLowHigh = b.ballotWords(excluded);
        const auto skipLowHigh = b.ballotWords(lanes);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        auto& bodyGuard = b.threadBit(*bodyLowHigh.first, *bodyLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &bodyGuard}, exportBits());
        b.block = &merge;
        auto& tailGuard = b.threadBit(*skipLowHigh.first, *skipLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &tailGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose own-bit mask excludes an own-bit read of the predicate's ballot", [&] { return optionalExclusionLanesTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose mask excludes lanes unrelated to the predicate", [&] { return !optionalExclusionLanesTail(true); });

    const auto optionalConstantVectorTail = [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& guard = predicate;
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& falseGuard = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        falseGuard.SetImmediateBool(false);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        auto& bodyNull = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&bodyNull, &falseGuard}, exportBits());
        b.block = &merge;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        auto& skipNull = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&skipNull, &falseGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may pair a copied tail whose dead null export rebuilds the same constant vector in each copy", [&] { return optionalConstantVectorTail(); });

    const auto optionalFalseGuardTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& guard = predicate;
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& nullValue = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        auto& bodyFalseGuard = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        bodyFalseGuard.SetImmediateBool(false);
        auto& skipGuard = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        skipGuard.SetImmediateBool(mismatch);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &bodyFalseGuard}, exportBits());
        b.block = &merge;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &guard}, exportBits());
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &skipGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may pair a copied tail whose dead export guard is a separately built false immediate", [&] { return optionalFalseGuardTail(false); });
    passed &= run("an optional wave body cannot pair a copied tail whose dead export guard is true instead of false on the skip side", [&] { return !optionalFalseGuardTail(true); });

    const auto optionalDeepStructuralTail = [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        constexpr std::uint32_t chainDepth = 25u;
        b.block = &body;
        IrValue* bodyChain = &predicate;
        for (std::uint32_t step = 0; step < chainDepth; ++step) bodyChain = &b.emit(IrOpcode::LogicalNot, IrType::Bool, {bodyChain});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, bodyChain}, exportBits());
        b.block = &merge;
        IrValue* skipChain = &predicate;
        for (std::uint32_t step = 0; step < chainDepth; ++step) skipChain = &b.emit(IrOpcode::LogicalNot, IrType::Bool, {skipChain});
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, skipChain}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body cannot pair a copied tail whose structural match exceeds the recursion depth limit", [&] { return !optionalDeepStructuralTail(); });

    const auto optionalBallotCopyDepthTail = [&](bool mismatch) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        constexpr std::uint32_t chainDepth = 15u;
        const auto chain = [&](IrValue& base) -> IrValue& {
            IrValue* current = &base;
            for (std::uint32_t step = 0; step < chainDepth; ++step) current = &b.emit(IrOpcode::LogicalNot, IrType::Bool, {current});
            return *current;
        };
        auto& bodyLanes = chain(predicate);
        auto& skipLanes = mismatch ? chain(helperPredicate(b, false)) : chain(predicate);
        const auto bodyLowHigh = b.ballotWords(bodyLanes);
        const auto skipLowHigh = b.ballotWords(skipLanes);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.startPc = 0x100u;
        bodyInfo.endPc = 0x108u;
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;
        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };
        b.block = &body;
        auto& bodyGuard = b.threadBit(*bodyLowHigh.first, *bodyLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &bodyGuard}, exportBits());
        b.block = &merge;
        auto& tailGuard = b.threadBit(*skipLowHigh.first, *skipLowHigh.second);
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &tailGuard}, exportBits());
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied tail whose ballot argument is a deep recomputed copy of the other's", [&] { return optionalBallotCopyDepthTail(false); });
    passed &= run("an optional wave body cannot leave through a copied tail whose ballot argument copy bottoms out on an unrelated value", [&] { return !optionalBallotCopyDepthTail(true); });

    const auto optionalHelperFreeBallot = [&](bool helperLive) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& zero = b.constant(0u);
        const auto [liveLow, liveHigh] = b.ballotWords(helperPredicate(b, helperLive));
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::Branch;
        bodyInfo.terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& written = b.select(predicate, b.constant(42u), zero);
        b.block = &merge;
        auto& merged = b.phi(IrType::U32, entry, zero);
        merged.AddPhiOperand(&body, &written);
        auto& kept = b.logicalAnd(b.threadBit(*liveLow, *liveHigh), b.emit(IrOpcode::INotEqual32, IrType::Bool, {&merged, &zero}));
        const auto [keptLow, keptHigh] = b.ballotWords(kept);
        b.keep(*keptLow);
        exportUnder(b, b.threadBit(*keptLow, *keptHigh), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may merge a value into a ballot whose argument is false on every helper lane", [&] { return optionalHelperFreeBallot(false); });
    passed &= run("an optional wave body cannot merge a value into a ballot that helper lanes contribute to", [&] { return !optionalHelperFreeBallot(true); });

    const auto optionalPixelRegion = [&](bool unmaskedArm) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& zero = b.constant(0u);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& join = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&left);
        body.AddBranch(&right);
        left.AddBranch(&join);
        right.AddBranch(&join);
        join.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        b.block = &body;
        auto& uniformBit = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.emit(IrOpcode::GetUserData, IrType::U32, {}), &zero});
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyInfo.terminator.condition = BranchCondition::SccNonZero;
        bodyInfo.terminator.trueBlock = left.Id();
        bodyInfo.terminator.falseBlock = right.Id();
        bodyInfo.condition = &uniformBit;
        for (const unsigned index : {2u, 3u, 4u}) {
            b.program.Metadata().blockInfo[index].terminator.kind = TerminatorKind::Branch;
            b.program.Metadata().blockInfo[index].terminator.trueBlock = index == 4u ? merge.Id() : join.Id();
        }
        b.block = &left;
        auto& leftValue = b.select(predicate, b.constant(42u), zero);
        b.block = &right;
        auto& rightValue = unmaskedArm ? b.constant(7u) : b.select(predicate, b.constant(43u), zero);
        b.block = &join;
        auto& joined = b.phi(IrType::U32, left, leftValue);
        joined.AddPhiOperand(&right, &rightValue);
        b.block = &merge;
        auto& merged = b.phi(IrType::U32, entry, zero);
        merged.AddPhiOperand(&join, &joined);
        b.keep(merged);
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body spanning several blocks preserves inactive values through its own phis", [&] { return optionalPixelRegion(false); });
    passed &= run("an optional wave body spanning several blocks cannot write an inactive lane on any of its paths", [&] { return !optionalPixelRegion(true); });

    const auto optionalPixelExit = [&](bool exitKeepsLanes) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& zero = b.constant(0u);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& body = b.newBlock();
        auto& exit = b.newBlock();
        auto& rest = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&exit);
        body.AddBranch(&rest);
        rest.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        b.block = &body;
        auto& uniformBit = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.emit(IrOpcode::GetUserData, IrType::U32, {}), &zero});
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyInfo.terminator.condition = BranchCondition::SccNonZero;
        bodyInfo.terminator.trueBlock = exit.Id();
        bodyInfo.terminator.falseBlock = rest.Id();
        bodyInfo.condition = &uniformBit;
        b.program.Metadata().blockInfo[2u].terminator.kind = TerminatorKind::Return;
        b.program.Metadata().blockInfo[3u].terminator.kind = TerminatorKind::Branch;
        b.program.Metadata().blockInfo[3u].terminator.trueBlock = merge.Id();
        b.block = &exit;
        auto& keepsNone = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        keepsNone.SetImmediateBool(false);
        exportUnder(b, exitKeepsLanes ? b.truth() : keepsNone, true, true);
        b.block = &rest;
        auto& restValue = b.select(predicate, b.constant(42u), zero);
        b.block = &merge;
        auto& merged = b.phi(IrType::U32, entry, zero);
        merged.AddPhiOperand(&rest, &restValue);
        b.keep(merged);
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may end the wave through an exit that keeps no lane", [&] { return optionalPixelExit(false); });
    passed &= run("an optional wave body cannot end the wave through an exit that keeps lanes", [&] { return !optionalPixelExit(true); });

    const auto nestedOptionalGuard = [&](bool unsafeInner, bool ballotEscape) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& base = helperPredicate(b, false);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        auto& inner = b.newBlock();
        auto& join = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        merge.AddBranch(&inner);
        merge.AddBranch(&join);
        inner.AddBranch(&join);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        b.program.Metadata().blockInfo[1u].terminator.kind = TerminatorKind::Branch;
        b.program.Metadata().blockInfo[1u].terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& taken = b.emit(IrOpcode::SelectU1, IrType::Bool, {&predicate, &b.truth(), &base});
        b.block = &merge;
        auto& merged = b.phi(IrType::Bool, entry, base);
        merged.AddPhiOperand(&body, &taken);
        auto& innerCondition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&merged});
        auto& mergeInfo = b.program.Metadata().blockInfo[2u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::ExecZero;
        mergeInfo.terminator.trueBlock = join.Id();
        mergeInfo.terminator.falseBlock = inner.Id();
        mergeInfo.condition = &innerCondition;
        b.program.Metadata().blockInfo[3u].terminator.kind = TerminatorKind::Branch;
        b.program.Metadata().blockInfo[3u].terminator.trueBlock = join.Id();
        b.block = &inner;
        auto& written = b.select(merged, b.constant(42u), b.constant(0u));
        if (unsafeInner) b.emit(IrOpcode::Discard, IrType::Void, {});
        b.block = &join;
        auto& joined = b.phi(IrType::U32, merge, b.constant(0u));
        joined.AddPhiOperand(&inner, &written);
        if (ballotEscape) {
            const auto [low, high] = b.ballotWords(merged);
            b.keep(b.threadBit(*low, *high));
            b.keep(b.add(*low, 1u));
        }
        b.keep(joined);
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body merge may guard another optional wave body", [&] { return nestedOptionalGuard(false, false); });
    passed &= run("an optional wave body merge cannot guard a body with side effects", [&] { return !nestedOptionalGuard(true, false); });
    passed &= run("an optional wave body merge cannot feed a ballot escaping the lane's own bit", [&] { return !nestedOptionalGuard(false, true); });

    passed &= run("an optional wave body merge may feed an own-lane ballot read", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& base = helperPredicate(b, false);
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        b.program.Metadata().blockInfo[1u].terminator.kind = TerminatorKind::Branch;
        b.program.Metadata().blockInfo[1u].terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& taken = b.emit(IrOpcode::SelectU1, IrType::Bool, {&predicate, &b.truth(), &base});
        b.block = &merge;
        auto& merged = b.phi(IrType::Bool, entry, base);
        merged.AddPhiOperand(&body, &taken);
        b.keep(b.ballotBit(merged));
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    });

    passed &= run("an active mask may flag a sample with an explicit lod", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        MemoryInfo memory{};
        memory.kind = ResourceKind::Image;
        memory.imageSampleFlags = RdnaImageSampleFlagLevelZero;
        b.program.Resources().memoryInfo.push_back(memory);
        auto& active = b.ballotBit(b.truth());
        auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&b.constant(0u)});
        auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
        auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
        MemoryFlags flags{0u, 0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        b.emit(IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address, &active}, bits);
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    });

    passed &= run("varying attribute sources cannot be treated as uniform any-active predicates", [&] {
        for (const auto opcode : {IrOpcode::GetAttribute, IrOpcode::GetInterpolationParameter, IrOpcode::GetInterpolationParameterF16, IrOpcode::GetTessellationAttribute}) {
            Builder b;
            b.program.Resources().stage = IrShaderStage::Pixel;
            auto& entry = *b.block;
            auto& varying = b.emit(opcode, IrType::U32, {&b.constant(0u), &b.constant(0u), &b.constant(0u)});
            auto& predicate = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&varying, &b.constant(0u)});
            auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
            auto& left = b.newBlock();
            auto& right = b.newBlock();
            entry.AddBranch(&left);
            entry.AddBranch(&right);
            auto& info = b.program.Metadata().blockInfo[0u];
            info.terminator.kind = TerminatorKind::ConditionalBranch;
            info.terminator.condition = BranchCondition::ExecZero;
            info.terminator.trueBlock = left.Id();
            info.terminator.falseBlock = right.Id();
            info.condition = &condition;
            b.block = &left;
            exportUnder(b, b.truth(), true, true);
            b.block = &right;
            auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&varying});
            auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
            auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
            b.emit(IrOpcode::ImageSampleRaw, IrType::U32x4, {&image, &sampler, &address});
            exportUnder(b, b.truth(), true, true);
            if (StencilReplaySafe(b.program)) return false;
        }
        return true;
    });

    const auto scalarExecSkip = [&](ResourceKind kind) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&scalarRead(b, kind), &b.constant(0u)});
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        auto& info = b.program.Metadata().blockInfo[0u];
        info.terminator.kind = TerminatorKind::ConditionalBranch;
        info.terminator.condition = BranchCondition::ExecZero;
        info.terminator.trueBlock = left.Id();
        info.terminator.falseBlock = right.Id();
        info.condition = &condition;
        b.block = &left;
        exportUnder(b, b.truth(), true, true);
        b.block = &right;
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("a scalar buffer value is a uniform exec-skip predicate", [&] { return scalarExecSkip(ResourceKind::ScalarBuffer); });
    passed &= run("a vector buffer value is not taken as a uniform exec-skip predicate", [&] { return !scalarExecSkip(ResourceKind::Buffer); });

    const auto anyActiveGate = [&](bool unrelatedLiveMask) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        const auto [low, high] = b.ballotWords(pixelPredicate(b));
        auto& own = b.threadBit(*low, *high);
        auto& words = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {low, high});
        auto& any = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&words, &b.constant(0u)});
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&any});
        auto& killed = b.newBlock();
        auto& kept = b.newBlock();
        entry.AddBranch(&killed);
        entry.AddBranch(&kept);
        auto& info = b.program.Metadata().blockInfo[0u];
        info.terminator.kind = TerminatorKind::ConditionalBranch;
        info.terminator.condition = BranchCondition::SccZero;
        info.terminator.trueBlock = killed.Id();
        info.terminator.falseBlock = kept.Id();
        info.condition = &condition;
        b.block = &killed;
        auto& falseValue = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        falseValue.SetImmediateBool(false);
        exportUnder(b, falseValue, true, true);
        b.block = &kept;
        exportUnder(b, unrelatedLiveMask ? b.truth() : own, true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("any-active early return is stable for the source mask's kept quads", [&] { return anyActiveGate(false); });
    passed &= run("an any-active early return cannot control unrelated kept invocations", [&] { return !anyActiveGate(true); });

    enum class DroppedTailShape { AnyLane, ExactWordCompare, SkipDropsExtra };
    const auto optionalBodyDroppedAnyLaneBallotTail = [&](DroppedTailShape shape) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& live = helperPredicate(b, false);
        auto& predicate = b.logicalAnd(live, pixelPredicate(b));
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        const auto [allLow, allHigh] = b.ballotWords(b.truth());
        auto& wqmMask = b.emit(IrOpcode::WqmU64, IrType::U64, {&b.emit(IrOpcode::CompositeConstructU64, IrType::U64, {allLow, allHigh})});
        auto& wqmLow = b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmMask, &b.constant(0u)});
        auto& wqmHigh = b.emit(IrOpcode::CompositeExtractU64, IrType::U32, {&wqmMask, &b.constant(1u)});
        const auto [liveLow, liveHigh] = b.ballotWords(live);
        auto& entryOwn = b.threadBit(b.wordAnd(*liveLow, wqmLow), b.wordAnd(*liveHigh, wqmHigh));
        const auto [predLow, predHigh] = b.ballotWords(predicate);
        auto& predOwn = b.threadBit(b.wordAnd(*predLow, wqmLow), b.wordAnd(*predHigh, wqmHigh));
        auto& value = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(1u), &b.constant(2u), &b.constant(3u), &b.constant(4u)});
        auto& nullValue = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&b.constant(0u), &b.constant(0u), &b.constant(0u), &b.constant(0u)});
        auto& falseGuard = b.program.CreateValue(IrOpcode::Void, IrType::Bool);
        falseGuard.SetImmediateBool(false);

        auto& bodyWork = b.newBlock();
        auto& bodyRejoin = b.newBlock();
        auto& bodyCopy = b.newBlock();
        auto& bodyExport = b.newBlock();
        auto& bodyNull = b.newBlock();
        auto& merge = b.newBlock();
        auto& skipExport = b.newBlock();
        auto& skipNull = b.newBlock();

        entry.AddBranch(&merge);
        entry.AddBranch(&bodyWork);
        bodyWork.AddBranch(&bodyCopy);
        bodyWork.AddBranch(&bodyRejoin);
        bodyRejoin.AddBranch(&merge);
        bodyCopy.AddBranch(&bodyNull);
        bodyCopy.AddBranch(&bodyExport);
        merge.AddBranch(&skipNull);
        merge.AddBranch(&skipExport);

        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = bodyWork.Id();
        entryInfo.condition = &condition;

        auto& bodyWorkInfo = b.program.Metadata().blockInfo[1u];
        bodyWorkInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyWorkInfo.terminator.condition = BranchCondition::SccZero;
        bodyWorkInfo.terminator.trueBlock = bodyCopy.Id();
        bodyWorkInfo.terminator.falseBlock = bodyRejoin.Id();
        bodyWorkInfo.condition = &b.truth();
        bodyWorkInfo.startPc = 0x200u;
        bodyWorkInfo.endPc = 0x208u;

        auto& bodyRejoinInfo = b.program.Metadata().blockInfo[2u];
        bodyRejoinInfo.terminator.kind = TerminatorKind::Branch;
        bodyRejoinInfo.terminator.trueBlock = merge.Id();
        bodyRejoinInfo.startPc = 0x200u;
        bodyRejoinInfo.endPc = 0x208u;

        b.block = &bodyWork;
        auto& bodyTestCoord = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &b.constant(1u)});
        auto& bodyMask = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&bodyTestCoord, &b.constant(0u)});
        auto& bodyKept = b.logicalAnd(predicate, bodyMask);
        auto& bodyDropped = b.logicalAnd(predOwn, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyKept}));
        auto& bodyLiveAfterTest = b.logicalAnd(live, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyDropped}));

        b.block = &bodyCopy;
        auto& bodySkipCleared = b.logicalAnd(entryOwn, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predOwn}));
        auto& bodyTailLanes = b.logicalAnd(bodyLiveAfterTest, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodySkipCleared}));
        const auto [bodyLow, bodyHigh] = b.ballotWords(bodyTailLanes);
        IrValue* bodyCondition = nullptr;
        if (shape == DroppedTailShape::ExactWordCompare) {
            bodyCondition = &b.emit(IrOpcode::IEqual32, IrType::Bool, {bodyLow, &b.constant(3u)});
        } else {
            auto& bodyOr = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {bodyLow, bodyHigh});
            auto& bodyAny = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&bodyOr, &b.constant(0u)});
            bodyCondition = &b.emit(IrOpcode::LogicalNot, IrType::Bool, {&bodyAny});
        }
        auto& bodyCopyInfo = b.program.Metadata().blockInfo[3u];
        bodyCopyInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        bodyCopyInfo.terminator.condition = BranchCondition::SccZero;
        bodyCopyInfo.terminator.trueBlock = bodyNull.Id();
        bodyCopyInfo.terminator.falseBlock = bodyExport.Id();
        bodyCopyInfo.condition = bodyCondition;
        bodyCopyInfo.startPc = 0x100u;
        bodyCopyInfo.endPc = 0x108u;

        b.block = &merge;
        auto& mergedPred = b.phi(IrType::Bool, entry, predicate);
        mergedPred.AddPhiOperand(&bodyRejoin, &predOwn);
        auto& skipCleared = b.logicalAnd(entryOwn, b.emit(IrOpcode::LogicalNot, IrType::Bool, {&mergedPred}));
        auto& skipClearedNot = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&skipCleared});
        IrValue* skipTailLanes = &b.logicalAnd(live, skipClearedNot);
        if (shape == DroppedTailShape::SkipDropsExtra) {
            auto& extraCoord = b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &b.constant(2u)});
            auto& extraMask = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&extraCoord, &b.constant(0u)});
            skipTailLanes = &b.logicalAnd(b.logicalAnd(live, extraMask), skipClearedNot);
        }
        const auto [skipLow, skipHigh] = b.ballotWords(*skipTailLanes);
        IrValue* skipCondition = nullptr;
        if (shape == DroppedTailShape::ExactWordCompare) {
            skipCondition = &b.emit(IrOpcode::IEqual32, IrType::Bool, {skipLow, &b.constant(3u)});
        } else {
            auto& skipOr = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {skipLow, skipHigh});
            auto& skipAny = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&skipOr, &b.constant(0u)});
            skipCondition = &b.emit(IrOpcode::LogicalNot, IrType::Bool, {&skipAny});
        }
        auto& mergeInfo = b.program.Metadata().blockInfo[6u];
        mergeInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        mergeInfo.terminator.condition = BranchCondition::SccZero;
        mergeInfo.terminator.trueBlock = skipNull.Id();
        mergeInfo.terminator.falseBlock = skipExport.Id();
        mergeInfo.condition = skipCondition;
        mergeInfo.startPc = 0x100u;
        mergeInfo.endPc = 0x108u;

        ExportInfo info{};
        info.kind = ExportTargetKind::Mrt;
        info.en = 15u;
        info.vm = true;
        const auto exportBits = [&] {
            ExportFlags flags{static_cast<std::uint32_t>(b.program.Metadata().exportInfo.size())};
            b.program.Metadata().exportInfo.push_back(info);
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            return bits;
        };

        b.block = &bodyExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.threadBit(*bodyLow, *bodyHigh)}, exportBits());
        b.program.Metadata().blockInfo[4u].startPc = 0x110u;
        b.program.Metadata().blockInfo[4u].endPc = 0x118u;

        b.block = &bodyNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &falseGuard}, exportBits());
        b.program.Metadata().blockInfo[5u].startPc = 0x120u;
        b.program.Metadata().blockInfo[5u].endPc = 0x128u;

        b.block = &skipExport;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&value, &b.threadBit(*skipLow, *skipHigh)}, exportBits());
        b.program.Metadata().blockInfo[7u].startPc = 0x110u;
        b.program.Metadata().blockInfo[7u].endPc = 0x118u;

        b.block = &skipNull;
        b.emit(IrOpcode::SetAttribute, IrType::Void, {&nullValue, &falseGuard}, exportBits());
        b.program.Metadata().blockInfo[8u].startPc = 0x120u;
        b.program.Metadata().blockInfo[8u].endPc = 0x128u;

        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body may leave through a copied any-lane tail whose ballot drops only body-cleared active lanes", [&] { return optionalBodyDroppedAnyLaneBallotTail(DroppedTailShape::AnyLane); });
    passed &= run("an optional wave body cannot leave through a copied tail whose exact ballot word check drops active lanes", [&] { return !optionalBodyDroppedAnyLaneBallotTail(DroppedTailShape::ExactWordCompare); });
    passed &= run("an optional wave body cannot leave through a copied any-lane tail when the skip copy drops extra active lanes", [&] { return !optionalBodyDroppedAnyLaneBallotTail(DroppedTailShape::SkipDropsExtra); });

    const auto optionalBodyMergeFeedsUniformFirstLaneMask = [&](bool uniformSource) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        auto& entry = *b.block;
        auto& predicate = pixelPredicate(b);
        auto& condition = b.emit(IrOpcode::LogicalNot, IrType::Bool, {&predicate});
        auto& baseMask = helperPredicate(b, false);
        auto& source = uniformSource
            ? b.add(scalarRead(b, ResourceKind::ScalarBuffer), 1u)
            : b.emit(IrOpcode::GetBuiltin, IrType::U32, {&b.constant(static_cast<std::uint32_t>(StageInputKind::FragCoord)), &b.constant(1u)});
        auto& body = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&body);
        entry.AddBranch(&merge);
        body.AddBranch(&merge);
        auto& entryInfo = b.program.Metadata().blockInfo[0u];
        entryInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        entryInfo.terminator.condition = BranchCondition::ExecZero;
        entryInfo.terminator.trueBlock = merge.Id();
        entryInfo.terminator.falseBlock = body.Id();
        entryInfo.condition = &condition;
        auto& bodyInfo = b.program.Metadata().blockInfo[1u];
        bodyInfo.terminator.kind = TerminatorKind::Branch;
        bodyInfo.terminator.trueBlock = merge.Id();
        b.block = &body;
        auto& inner = pixelPredicate(b);
        auto& takenMask = b.emit(IrOpcode::SelectU1, IrType::Bool, {&predicate, &inner, &baseMask});
        b.block = &merge;
        auto& mergedMask = b.phi(IrType::Bool, entry, baseMask);
        mergedMask.AddPhiOperand(&body, &takenMask);
        b.keep(b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&source, &mergedMask}));
        exportUnder(b, b.truth(), true, true);
        return StencilReplaySafe(b.program);
    };

    passed &= run("an optional wave body merge may feed the exec mask of a wave-uniform first-lane read", [&] { return optionalBodyMergeFeedsUniformFirstLaneMask(true); });
    passed &= run("an optional wave body merge cannot feed a varying first-lane read", [&] { return !optionalBodyMergeFeedsUniformFirstLaneMask(false); });

    passed &= run("kept invocations must be covered by the stencil export guard", [&] {
        Builder b;
        auto& written = b.mask(16u);
        exportUnder(b, written, true, false);
        exportUnder(b, b.logicalAnd(written, b.mask(8u)), false, true);
        if (!StencilReferenceDefinedForKeptInvocations(b.program)) return false;
        exportUnder(b, b.truth(), false, true);
        return !StencilReferenceDefinedForKeptInvocations(b.program);
    });

    passed &= run("an export on one branch does not cover a kept return on another", [&] {
        Builder b;
        auto& entry = *b.block;
        auto& left = b.newBlock();
        auto& right = b.newBlock();
        auto& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        auto& metadata = b.program.Metadata().blockInfo;
        metadata[0].terminator = {TerminatorKind::ConditionalBranch, BranchCondition::Unknown, left.Id(), right.Id()};
        metadata[1].terminator = {TerminatorKind::Branch, BranchCondition::Always, merge.Id()};
        metadata[2].terminator = {TerminatorKind::Branch, BranchCondition::Always, merge.Id()};
        b.block = &left;
        exportUnder(b, b.truth(), true, false);
        b.block = &merge;
        exportUnder(b, b.truth(), false, true);
        return !StencilReferenceDefinedForKeptInvocations(b.program);
    });

    passed &= run("an implicit-LOD pixel sample reads its quad's coordinates and keeps the select", [&] {
        return !sample(IrShaderStage::Pixel, 0u);
    });

    passed &= run("plain compute samples preserve inactive neighbors' coordinates", [&] {
        return !sample(IrShaderStage::Compute, 0u);
    });
    passed &= run("biased compute samples preserve inactive neighbors' coordinates", [&] {
        return !sample(IrShaderStage::Compute, RdnaImageSampleFlagBias);
    });
    passed &= run("clamped compute samples preserve inactive neighbors' coordinates", [&] {
        return !sample(IrShaderStage::Compute, RdnaImageSampleFlagLodClamp);
    });

    passed &= run("explicit-LOD compute samples remain lane-local", [&] {
        return sample(IrShaderStage::Compute, RdnaImageSampleFlagLevelZero) && sample(IrShaderStage::Compute, RdnaImageSampleFlagLod) && sample(IrShaderStage::Compute, RdnaImageSampleFlagDerivative);
    });

    passed &= run("an implicit-LOD pixel sample under whole quad mode reads no masked quad and drops the select", [&] {
        return sample(IrShaderStage::Pixel, 0u, IrOpcode::ImageSampleRaw, true);
    });
    passed &= run("an explicit-LOD sample reads only its lane and drops the select", [&] {
        return sample(IrShaderStage::Pixel, RdnaImageSampleFlagLevelZero) && sample(IrShaderStage::Mesh, 0u);
    });

    passed &= run("a pixel gather without an LOD of its own takes it from the quad and keeps the select", [&] {
        return !sample(IrShaderStage::Pixel, 0u, IrOpcode::ImageGatherRaw) && !sample(IrShaderStage::Pixel, RdnaImageSampleFlagBias, IrOpcode::ImageGatherRaw);
    });

    passed &= run("a gather with an explicit LOD reads only its lane and drops the select", [&] {
        return sample(IrShaderStage::Pixel, RdnaImageSampleFlagLevelZero, IrOpcode::ImageGatherRaw) && sample(IrShaderStage::Pixel, RdnaImageSampleFlagLod, IrOpcode::ImageGatherRaw) &&
               sample(IrShaderStage::Mesh, 0u, IrOpcode::ImageGatherRaw);
    });

    passed &= run("an image size query reads only its lane's level and drops the select", [] {
        Builder b;
        auto& exec = b.mask(16u);
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&written});
        auto& size = b.emit(IrOpcode::ImageQueryDimensions, IrType::U32x4, {&b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {}), &address});
        b.keep(b.select(exec, b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&size, &b.constant(0u)}), old));
        return b.eliminate() == 1u && removed(written);
    });

    const auto guarded = [](IrOpcode opcode, bool sameExec, bool asActive) {
        Builder b;
        auto& wide = b.mask(48u);
        auto& exec = b.logicalAnd(wide, b.mask(16u));
        auto& old = b.lane();
        auto& written = b.select(exec, b.add(old, 1u), old);
        IrValue& active = asActive ? b.emit(IrOpcode::INotEqual32, IrType::Bool, {&written, &b.constant(0u)}) : sameExec ? exec : wide;
        switch (opcode) {
            case IrOpcode::WriteSharedU32:
                b.emit(opcode, IrType::Void, {&old, &written, &active});
                break;
            case IrOpcode::LoadBufferU32:
                b.keep(b.select(exec, b.emit(opcode, IrType::U32, {&b.emit(IrOpcode::GetBufferResource, IrType::BufferResource, {}), &written, &b.constant(0u), &b.constant(0u), &old, &active}), old));
                break;
            case IrOpcode::ImageRead: {
                auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&written, &old});
                auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
                auto& previous = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&old, &old, &old, &old});
                auto& read = b.emit(opcode, IrType::U32x4, {&image, &address, &previous, &active});
                b.keep(b.select(exec, b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&read, &b.constant(0u)}), old));
                break;
            }
            case IrOpcode::ImageWrite: {
                auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&old, &old});
                auto& texel = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&written, &old, &old, &old});
                b.emit(opcode, IrType::Void, {&b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {}), &address, &texel, &active});
                break;
            }
            default:
                b.emit(opcode, IrType::Void, {&b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&written, &old, &old, &old}), &active});
                break;
        }
        b.eliminate();
        return removed(written);
    };

    passed &= run("a store, load or export whose exec implies the write's exec drops the select", [&] {
        return guarded(IrOpcode::WriteSharedU32, true, false) && guarded(IrOpcode::LoadBufferU32, true, false) && guarded(IrOpcode::ImageRead, true, false) && guarded(IrOpcode::SetAttribute, true, false);
    });

    passed &= run("a store, load or export under a wider exec keeps the select", [&] {
        return !guarded(IrOpcode::WriteSharedU32, false, false) && !guarded(IrOpcode::LoadBufferU32, false, false) && !guarded(IrOpcode::ImageRead, false, false) && !guarded(IrOpcode::SetAttribute, false, false);
    });

    passed &= run("an image write under the write's exec drops the select, under a wider exec or as its exec keeps it", [&] {
        return guarded(IrOpcode::ImageWrite, true, false) && !guarded(IrOpcode::ImageWrite, false, false) && !guarded(IrOpcode::ImageWrite, true, true);
    });

    passed &= run("a value used as a store's exec keeps the select", [&] {
        return !guarded(IrOpcode::WriteSharedU32, true, true);
    });

    passed &= run("an atomic keeps the select", [&] {
        return !guarded(IrOpcode::SharedAtomicIAdd32, true, false);
    });

    passed &= run("a write under whole quad mode read only by the lanes it was widened from drops the select in every stage", [&] {
        const auto widened = [&](IrShaderStage stage) {
            Builder b;
            b.program.Resources().stage = stage;
            auto& live = b.mask(16u);
            auto& quads = wholeQuads(b, live);
            auto& old = b.lane();
            auto& written = b.select(quads, b.add(old, 1u), old);
            auto& next = b.select(b.logicalAnd(live, b.mask(8u)), b.add(written, 2u), old);
            b.keep(next);
            return b.eliminate() != 0u && removed(written) && !removed(next);
        };
        return widened(IrShaderStage::Pixel) && widened(IrShaderStage::Compute);
    });

    passed &= run("a write under whole quad mode read by a lane outside the widened mask keeps the select in compute", [&] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Compute;
        auto& live = b.mask(16u);
        auto& quads = wholeQuads(b, live);
        auto& old = b.lane();
        auto& written = b.select(quads, b.add(old, 1u), old);
        auto& next = b.select(b.mask(32u), b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 0u && !removed(written);
    });

    passed &= run("a write under whole quad mode read only by the lanes it was widened from drops the select", [&] {
        Builder b;
        auto& live = b.mask(16u);
        auto& quads = wholeQuads(b, live);
        auto& old = b.lane();
        auto& written = b.select(quads, b.add(old, 1u), old);
        auto& next = b.select(b.logicalAnd(live, b.mask(8u)), b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() != 0u && removed(written) && !removed(next);
    });

    passed &= run("a write under whole quad mode read by other lanes keeps the select", [&] {
        Builder b;
        auto& live = b.mask(16u);
        auto& quads = wholeQuads(b, live);
        auto& old = b.lane();
        auto& written = b.select(quads, b.add(old, 1u), old);
        auto& next = b.select(b.mask(32u), b.add(written, 2u), old);
        b.keep(next);
        return b.eliminate() == 0u && !removed(written);
    });

    const auto shaded = [](std::uint32_t units) {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Pixel;
        MemoryInfo memory;
        memory.kind = ResourceKind::Image;
        memory.imageSampleFlags = RdnaImageSampleFlagLevelZero;
        b.program.Resources().memoryInfo.push_back(memory);
        MemoryFlags flags{0u, 0u};
        std::uint64_t bits = 0;
        std::memcpy(&bits, &flags, sizeof(flags));
        auto& exec = b.mask(48u);
        auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
        auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
        IrValue* color = &b.lane();
        IrValue* address = nullptr;
        std::uint32_t kept = 0;
        std::vector<IrValue*> compared;
        for (std::uint32_t unit = 0; unit < units; ++unit) {
            auto& sum = b.add(*color, unit);
            auto& low = b.emit(IrOpcode::ULessThan32, IrType::Bool, {&sum, &b.constant(100u + unit)});
            compared.push_back(&b.select(low, sum, b.add(*color, 1u)));
            address = &b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {compared.back(), color});
            auto& gathered = b.emit(IrOpcode::ImageGatherRaw, IrType::U32x4, {&image, &sampler, address}, bits);
            color = &b.select(exec, b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&gathered, &b.constant(0u)}), *color);
        }
        b.emit(IrOpcode::ImageWrite, IrType::Void, {&image, address, &b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {color, color, color, color}), &exec});
        const auto stats = MaskedSelectEliminator{}.Eliminate(b.program);
        for (const IrValue* select : compared) kept += removed(*select) ? 0u : 1u;
        return std::pair{stats, kept};
    };

    passed &= run("selects that each reach the rest of the program are settled in steps that grow with the program, not with its square", [&] {
        const auto [small, smallKept] = shaded(500u);
        const auto [large, largeKept] = shaded(4000u);
        return small.removedSelects == 500u && smallKept == 500u && large.removedSelects == 4000u && largeKept == 4000u && small.steps != 0u && large.steps <= 9u * small.steps && large.steps < 90'000u;
    });

    passed &= run("layer replay permits local LDS but rejects GDS access", [] {
        Builder b;
        b.program.Resources().stage = IrShaderStage::Mesh;
        MemoryInfo memory{};
        memory.kind = ResourceKind::Lds;
        b.program.Resources().memoryInfo.push_back(memory);
        b.emit(IrOpcode::StoreShared, IrType::Void, {&b.constant(0u), &b.constant(1u)});
        if (!LayerReplaySafe(b.program)) return false;
        b.program.Resources().memoryInfo.front().kind = ResourceKind::Gds;
        return !LayerReplaySafe(b.program);
    });

    passed &= run("layer replay distinguishes read-only address access from address writes", [] {
        Builder b;
        b.program.Info().usesDma = true;
        auto& address = b.emit(IrOpcode::GetAddressResource, IrType::AddressResource, {});
        auto& offset = b.constant(0u);
        auto& active = b.truth();
        b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&address, &offset, &offset, &active});
        if (!LayerReplaySafe(b.program)) return false;
        b.program.Info().bdaWrites = true;
        if (LayerReplaySafe(b.program)) return false;
        b.program.Info().bdaWrites = false;
        b.emit(IrOpcode::StoreAddressU32, IrType::Void, {&address, &offset, &offset, &b.constant(1u), &active});
        return !LayerReplaySafe(b.program);
    });

    passed &= run("layer replay rejects guest buffer stores and shader clocks", [] {
        Builder written;
        auto& buffer = written.emit(IrOpcode::GetBufferResource, IrType::BufferResource, {});
        written.emit(IrOpcode::StoreBuffer, IrType::Void, {&buffer, &written.constant(0u), &written.constant(1u)});
        if (LayerReplaySafe(written.program)) return false;
        for (const auto opcode : {IrOpcode::ShaderClock, IrOpcode::RealtimeClock}) {
            Builder clock;
            clock.emit(opcode, IrType::U64, {});
            if (LayerReplaySafe(clock.program)) return false;
        }
        return true;
    });

    return passed ? 0 : 1;
}
