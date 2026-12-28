#include "IntermediateRepresentation/IrBuilder.hpp"
#include "Optimization/ConstantFolder.hpp"
#include "Optimization/DeadCodeEliminator.hpp"
#include <cstdint>
#include <cstdio>
#include <stdexcept>

using namespace ShaderRecompiler;

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Program {
    IrProgram program;
    IrBuilder builder{program};
    IrValue* lane = nullptr;
    IrValue* condition = nullptr;
    IrValue* other = nullptr;
    std::uint32_t values = 0;

    Program() {
        auto& block = program.CreateBlock();
        program.BlockOrder().push_back(&block);
        BlockInfo info;
        info.id = 0;
        info.terminator.kind = TerminatorKind::Return;
        program.Metadata().blockInfo.push_back(info);
        program.SetEntryBlock(block);
        builder.SetInsertionPoint(block);
        lane = &builder.Emit(IrOpcode::LaneId, IrType::U32, {});
        condition = &builder.Emit(IrOpcode::ULessThan32, IrType::Bool, {lane, &builder.Constant(16u)});
        other = &builder.Emit(IrOpcode::ULessThan32, IrType::Bool, {lane, &builder.Constant(8u)});
    }

    IrValue& value() {
        return builder.Emit(IrOpcode::IAdd32, IrType::U32, {lane, &builder.Constant(++values)});
    }

    IrValue& select(IrValue& selector, IrValue& onTrue, IrValue& onFalse) {
        return builder.Emit(IrOpcode::SelectU32, IrType::U32, {&selector, &onTrue, &onFalse});
    }

    const IrValue* folded(IrValue& result) {
        auto& reference = builder.Emit(IrOpcode::ReferenceU32, IrType::Void, {&result});
        ValidateProgram(program, true);
        ConstantFolder{}.Fold(program);
        DeadCodeEliminator{}.RemoveIdentities(program);
        DeadCodeEliminator{}.Eliminate(program);
        ValidateProgram(program, true);
        return reference.Argument(0)->Resolve();
    }
};

bool Selects(const IrValue* value, const IrValue* selector, const IrValue* onTrue, const IrValue* onFalse) {
    return value->Opcode() == IrOpcode::SelectU32 && value->Argument(0)->Resolve() == selector && value->Argument(1)->Resolve() == onTrue && value->Argument(2)->Resolve() == onFalse;
}

void CheckFalseArm() {
    Program p;
    auto& kept = p.value();
    auto& dropped = p.value();
    auto& fallback = p.value();
    auto& inner = p.select(*p.condition, dropped, fallback);
    const auto* result = p.folded(p.select(*p.condition, kept, inner));
    Require(Selects(result, p.condition, &kept, &fallback), "a select in the false arm of a select on the same condition was not folded to its false arm");
    Require(!inner.HasUses(), "the folded inner select is still used");
}

void CheckTrueArm() {
    Program p;
    auto& kept = p.value();
    auto& dropped = p.value();
    auto& fallback = p.value();
    const auto* result = p.folded(p.select(*p.condition, p.select(*p.condition, kept, dropped), fallback));
    Require(Selects(result, p.condition, &kept, &fallback), "a select in the true arm of a select on the same condition was not folded to its true arm");
}

void CheckChain() {
    Program p;
    auto& last = p.value();
    auto& fallback = p.value();
    auto* chain = &p.select(*p.condition, p.value(), fallback);
    chain = &p.select(*p.condition, p.value(), *chain);
    const auto* result = p.folded(p.select(*p.condition, last, *chain));
    Require(Selects(result, p.condition, &last, &fallback), "a chain of selects on one condition did not fold to the last write and the fallback");
}

void CheckEqualArms() {
    Program p;
    auto& same = p.value();
    const auto* result = p.folded(p.select(*p.condition, same, p.select(*p.condition, p.value(), same)));
    Require(result == &same, "a select whose arms become equal after folding was not replaced by that value");
}

void CheckOtherCondition() {
    Program p;
    auto& kept = p.value();
    auto& inner = p.select(*p.other, p.value(), p.value());
    const auto* result = p.folded(p.select(*p.condition, kept, inner));
    Require(Selects(result, p.condition, &kept, &inner), "a select nested under a different condition was folded");
}

void CheckNegatedConditionInTrueArm() {
    Program p;
    auto& fallback = p.value();
    auto& innerTrue = p.value();
    auto& innerFalse = p.value();
    auto& negated = p.builder.LogicalNot(*p.condition);
    auto& inner = p.select(negated, innerTrue, innerFalse);
    const auto* result = p.folded(p.select(*p.condition, inner, fallback));
    Require(Selects(result, p.condition, &innerFalse, &fallback), "a negated condition in the true arm did not select the opposite inner arm");
    Require(!inner.HasUses(), "the folded inner select in the true arm is still used");
}

void CheckNegatedConditionInFalseArm() {
    Program p;
    auto& fallback = p.value();
    auto& innerTrue = p.value();
    auto& innerFalse = p.value();
    auto& negated = p.builder.LogicalNot(*p.condition);
    auto& inner = p.select(negated, innerTrue, innerFalse);
    const auto* result = p.folded(p.select(*p.condition, fallback, inner));
    Require(Selects(result, p.condition, &fallback, &innerTrue), "a negated condition in the false arm did not select the opposite inner arm");
    Require(!inner.HasUses(), "the folded inner select in the false arm is still used");
}

void CheckSharedInnerSelectRemainsUsed() {
    Program p;
    auto& shared = p.value();
    auto& innerOther = p.value();
    auto& fallback = p.value();
    auto& negated = p.builder.LogicalNot(*p.condition);
    auto& inner = p.select(negated, innerOther, shared);
    auto& innerReference = p.builder.Emit(IrOpcode::ReferenceU32, IrType::Void, {&inner});
    const auto* result = p.folded(p.select(*p.condition, inner, fallback));
    Require(Selects(result, p.condition, &shared, &fallback), "a shared negated-condition select chose the wrong arm");
    Require(inner.HasUses() && innerReference.Argument(0)->Resolve() == &inner, "folding the outer select removed a still-referenced inner select");
}

void CheckNegatedOtherConditionIsNotRelated() {
    Program p;
    auto& kept = p.value();
    auto& innerTrue = p.value();
    auto& innerFalse = p.value();
    auto& negatedOther = p.builder.LogicalNot(*p.other);
    auto& inner = p.select(negatedOther, innerTrue, innerFalse);
    const auto* result = p.folded(p.select(*p.condition, kept, inner));
    Require(Selects(result, p.condition, &kept, &inner), "a negated unrelated predicate was treated as the outer condition");
    Require(inner.Argument(0)->Resolve() == &negatedOther, "a negated unrelated predicate was removed from the inner select");
}

void CheckPhisOfDifferentMerges() {
    IrProgram program;
    for (std::uint32_t id = 0; id < 5u; ++id) {
        auto& block = program.CreateBlock();
        program.BlockOrder().push_back(&block);
        BlockInfo info;
        info.id = id;
        info.terminator.kind = TerminatorKind::Return;
        program.Metadata().blockInfo.push_back(info);
    }
    const auto& blocks = program.BlockOrder();
    program.SetEntryBlock(*blocks[0]);
    IrBuilder builder(program);
    builder.SetInsertionPoint(*blocks[0]);
    auto& lane = builder.Emit(IrOpcode::LaneId, IrType::U32, {});
    auto& kept = builder.Emit(IrOpcode::IAdd32, IrType::U32, {&lane, &builder.Constant(1u)});
    auto& written = builder.Emit(IrOpcode::IAdd32, IrType::U32, {&lane, &builder.Constant(2u)});
    const auto below = [&](std::uint32_t limit) -> IrValue& {
        return builder.Emit(IrOpcode::ULessThan32, IrType::Bool, {&lane, &builder.Constant(limit)});
    };
    const auto writeUnless = [&](std::uint32_t head, IrValue& condition) -> IrValue& {
        blocks[head]->AddBranch(blocks[head + 2u]);
        blocks[head]->AddBranch(blocks[head + 1u]);
        blocks[head + 1u]->AddBranch(blocks[head + 2u]);
        auto& headInfo = program.Metadata().blockInfo[head];
        headInfo.terminator.kind = TerminatorKind::ConditionalBranch;
        headInfo.terminator.trueBlock = head + 2u;
        headInfo.terminator.falseBlock = head + 1u;
        headInfo.condition = &condition;
        auto& writeInfo = program.Metadata().blockInfo[head + 1u];
        writeInfo.terminator.kind = TerminatorKind::Branch;
        writeInfo.terminator.trueBlock = head + 2u;
        builder.SetInsertionPoint(*blocks[head + 2u]);
        auto& phi = builder.Emit(IrOpcode::Phi, IrType::U32, {});
        phi.AddPhiOperand(blocks[head], &kept);
        phi.AddPhiOperand(blocks[head + 1u], &written);
        return phi;
    };
    auto& first = writeUnless(0u, below(4u));
    auto& second = writeUnless(2u, below(8u));
    auto& selector = below(16u);
    auto& select = builder.Emit(IrOpcode::SelectU32, IrType::U32, {&selector, &first, &second});
    auto& reference = builder.Emit(IrOpcode::ReferenceU32, IrType::Void, {&select});
    ValidateProgram(program, true);
    ConstantFolder{}.Fold(program);
    DeadCodeEliminator{}.RemoveIdentities(program);
    DeadCodeEliminator{}.Eliminate(program);
    ValidateProgram(program, true);
    Require(Selects(reference.Argument(0)->Resolve(), &selector, &first, &second), "a select between phis of different merge blocks was folded to one of them");
}

void CheckEqualConstants() {
    Program p;
    auto& first = p.builder.Constant(7u);
    auto& second = p.builder.Constant(7u);
    const auto* result = p.folded(p.select(*p.condition, first, second));
    Require(result->HasImmediate() && result->ImmediateU32() == 7u, "a select between two equal constants was not folded");
}

}

int main() {
    try {
        CheckFalseArm();
        CheckTrueArm();
        CheckChain();
        CheckEqualArms();
        CheckOtherCondition();
        CheckNegatedConditionInTrueArm();
        CheckNegatedConditionInFalseArm();
        CheckSharedInnerSelectRemainsUsed();
        CheckNegatedOtherConditionIsNotRelated();
        CheckEqualConstants();
        CheckPhisOfDifferentMerges();
        std::puts("constant select tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
