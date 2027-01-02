#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/ReadLaneEliminator.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <initializer_list>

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
        return created;
    }

    IrValue& constant(std::uint32_t value) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::U32);
        created.SetImmediateU32(value);
        return created;
    }

    IrValue& emit(IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        auto& created = program.CreateValue(opcode, type);
        for (auto* argument : arguments) created.AddArgument(argument);
        block->AppendInstruction(&created);
        return created;
    }

    IrValue& unknown() {
        return emit(IrOpcode::LaneId, IrType::U32, {});
    }

    void keep(IrValue& value) {
        static_cast<void>(emit(IrOpcode::ReferenceU32, IrType::Void, {&value}));
    }
};

struct Spill {
    Builder b;
    IrValue* stored = nullptr;
    IrValue* read = nullptr;
};

Spill SpillWrittenInBranch(bool storedBeforeBranch, bool prefixBeforeRead = false) {
    Spill spill;
    auto& b = spill.b;
    IrBlock& entry = *b.block;
    IrBlock& then = b.newBlock();
    IrBlock& merge = b.newBlock();
    entry.AddBranch(&then);
    entry.AddBranch(&merge);
    then.AddBranch(&merge);
    auto& initial = b.unknown();
    if (storedBeforeBranch) spill.stored = &b.unknown();
    b.block = &then;
    if (!storedBeforeBranch) spill.stored = &b.unknown();
    auto& written = b.emit(IrOpcode::WriteLane, IrType::U32, {spill.stored, &b.constant(5u), &initial});
    b.block = &merge;
    auto& slot = b.emit(IrOpcode::Phi, IrType::U32, {});
    slot.AddPhiOperand(&entry, &initial);
    slot.AddPhiOperand(&then, &written);
    if (prefixBeforeRead) static_cast<void>(b.unknown());
    spill.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {&slot, &b.constant(5u)});
    b.keep(*spill.read);
    return spill;
}

Spill SpillBehindSelects(std::size_t selects, bool throughPhi) {
    Spill spill;
    auto& b = spill.b;
    IrBlock& entry = *b.block;
    auto& initial = b.unknown();
    spill.stored = &b.unknown();
    auto* slot = &b.emit(IrOpcode::WriteLane, IrType::U32, {spill.stored, &b.constant(5u), &initial});
    auto& selected = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(0u)});
    IrBlock* written = nullptr;
    IrValue* spilled = slot;
    if (throughPhi) {
        written = &b.newBlock();
        entry.AddBranch(written);
        b.block = written;
    }
    for (std::size_t index = 0; index < selects; ++index) slot = &b.emit(IrOpcode::SelectU32, IrType::U32, {&selected, &b.unknown(), slot});
    if (throughPhi) {
        IrBlock& merge = b.newBlock();
        entry.AddBranch(&merge);
        written->AddBranch(&merge);
        b.block = &merge;
        auto& merged = b.emit(IrOpcode::Phi, IrType::U32, {});
        merged.AddPhiOperand(&entry, spilled);
        merged.AddPhiOperand(written, slot);
        slot = &merged;
    }
    spill.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {slot, &b.constant(5u)});
    b.keep(*spill.read);
    return spill;
}

bool expect(const char* name, bool condition) {
    if (!condition) std::fprintf(stderr, "%s\n", name);
    return condition;
}

bool run(const char* name, const std::function<bool()>& test) {
    try {
        return expect(name, test());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", name, error.what());
        return false;
    }
}


struct LoopSpill {
    Builder b;
    IrBlock* entry = nullptr;
    IrBlock* loop = nullptr;
    IrBlock* then = nullptr;
    IrBlock* merge = nullptr;
    IrValue* stored = nullptr;
    IrValue* read = nullptr;
};

LoopSpill SpillWrittenInSomeIterations(bool maskedWrite, bool loadedFromUserData = false) {
    LoopSpill spill;
    auto& b = spill.b;
    spill.entry = b.block;
    spill.loop = &b.newBlock();
    spill.then = &b.newBlock();
    spill.merge = &b.newBlock();
    IrBlock& exit = b.newBlock();
    spill.entry->AddBranch(spill.loop);
    spill.loop->AddBranch(spill.then);
    spill.loop->AddBranch(spill.merge);
    spill.then->AddBranch(spill.merge);
    spill.merge->AddBranch(spill.loop);
    spill.merge->AddBranch(&exit);
    b.block = spill.loop;
    auto& carried = b.emit(IrOpcode::Phi, IrType::U32, {});
    if (loadedFromUserData) spill.stored = &b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&b.emit(IrOpcode::GetUserData, IrType::U32, {&b.constant(0u)}), &b.constant(0u), &b.constant(0u)});
    else spill.stored = &b.unknown();
    b.block = spill.then;
    IrValue* written = &b.emit(IrOpcode::WriteLane, IrType::U32, {spill.stored, &b.constant(5u), &carried});
    if (maskedWrite) {
        auto& active = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(0u)});
        written = &b.emit(IrOpcode::SelectU32, IrType::U32, {&active, written, &carried});
    }
    b.block = spill.merge;
    auto& slot = b.emit(IrOpcode::Phi, IrType::U32, {});
    slot.AddPhiOperand(spill.loop, &carried);
    slot.AddPhiOperand(spill.then, written);
    spill.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {&slot, &b.constant(5u)});
    b.keep(*spill.read);
    carried.AddPhiOperand(spill.entry, &b.constant(0u));
    carried.AddPhiOperand(spill.merge, &slot);
    return spill;
}

IrValue* incoming(const IrValue& phi, const IrBlock* predecessor) {
    for (std::size_t index = 0; index < phi.ArgumentCount(); index++) {
        if (phi.PhiBlock(index) == predecessor) return phi.Argument(index)->Resolve();
    }
    return nullptr;
}

struct Election {
    Builder b;
    IrValue* read = nullptr;
    IrValue* value = nullptr;
};

Election electionRead(bool withPhi, bool perLane) {
    Election el;
    auto& b = el.b;
    IrBlock& entry = *b.block;
    IrBlock& loop = b.newBlock();
    IrBlock& exit = b.newBlock();
    entry.AddBranch(&loop);
    loop.AddBranch(&loop);
    loop.AddBranch(&exit);
    el.value = &b.unknown();
    auto& truthy = b.emit(IrOpcode::INotEqual32, IrType::Bool, {el.value, &b.constant(0u)});
    auto& ballotEntry = b.emit(IrOpcode::Ballot, IrType::Vec4U32, {&truthy});
    auto& maskEntryLo = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballotEntry, &b.constant(0u)});
    auto& maskEntryHi = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballotEntry, &b.constant(1u)});
    b.block = &loop;
    IrValue* maskLo = &maskEntryLo;
    IrValue* maskHi = &maskEntryHi;
    if (withPhi) {
        auto& phiLo = b.emit(IrOpcode::Phi, IrType::U32, {});
        auto& phiHi = b.emit(IrOpcode::Phi, IrType::U32, {});
        auto& ballotLoop = b.emit(IrOpcode::Ballot, IrType::Vec4U32, {&truthy});
        auto& clearedLo = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballotLoop, &b.constant(0u)});
        auto& clearedHi = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballotLoop, &b.constant(1u)});
        auto& feedLo = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&phiLo, &clearedLo});
        auto& feedHi = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&phiHi, &clearedHi});
        phiLo.AddPhiOperand(&entry, &maskEntryLo);
        phiLo.AddPhiOperand(&loop, &feedLo);
        phiHi.AddPhiOperand(&entry, &maskEntryHi);
        phiHi.AddPhiOperand(&loop, &feedHi);
        maskLo = &phiLo;
        maskHi = &phiHi;
    }
    if (perLane) {
        auto& contaminated = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {maskLo, &b.unknown()});
        maskLo = &contaminated;
    }
    auto& lsbLo = b.emit(IrOpcode::FindILsb32, IrType::U32, {maskLo});
    auto& lsbHi = b.emit(IrOpcode::FindILsb32, IrType::U32, {maskHi});
    auto& anyLo = b.emit(IrOpcode::INotEqual32, IrType::Bool, {maskLo, &b.constant(0u)});
    auto& anyHi = b.emit(IrOpcode::INotEqual32, IrType::Bool, {maskHi, &b.constant(0u)});
    auto& hiPlus = b.emit(IrOpcode::IAdd32, IrType::U32, {&lsbHi, &b.constant(32u)});
    auto& inner = b.emit(IrOpcode::SelectU32, IrType::U32, {&anyHi, &hiPlus, &b.constant(0xffffffffu)});
    auto& elect = b.emit(IrOpcode::SelectU32, IrType::U32, {&anyLo, &lsbLo, &inner});
    el.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {el.value, &elect});
    b.keep(*el.read);
    b.block = &exit;
    return el;
}


Election electionShaped(bool loOnly, bool divergentBallots, std::uint32_t fallbackConstant, std::uint32_t hiOffset, bool equalTest, IrType valueType) {
    Election el;
    auto& b = el.b;
    IrBlock& entry = *b.block;
    IrValue* maskLo = nullptr;
    IrValue* maskHi = nullptr;
    if (valueType == IrType::U32) el.value = &b.unknown();
    else el.value = &b.emit(IrOpcode::LaneId, valueType, {});
    const auto test32 = [&](IrValue* mask) {
        return &b.emit(equalTest ? IrOpcode::IEqual32 : IrOpcode::INotEqual32, IrType::Bool, {mask, &b.constant(0u)});
    };
    if (divergentBallots) {
        IrBlock& left = b.newBlock();
        IrBlock& right = b.newBlock();
        IrBlock& merge = b.newBlock();
        entry.AddBranch(&left);
        entry.AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        IrValue *llo = nullptr, *lhi = nullptr, *rlo = nullptr, *rhi = nullptr;
        const auto ballotMasks = [&](IrBlock* blk, IrValue*& lo, IrValue*& hi) {
            b.block = blk;
            auto& truthy = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(0u)});
            auto& ballot = b.emit(IrOpcode::Ballot, IrType::Vec4U32, {&truthy});
            lo = &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)});
            hi = &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(1u)});
        };
        ballotMasks(&left, llo, lhi);
        ballotMasks(&right, rlo, rhi);
        b.block = &merge;
        auto& phiLo = b.emit(IrOpcode::Phi, IrType::U32, {});
        phiLo.AddPhiOperand(&left, llo);
        phiLo.AddPhiOperand(&right, rlo);
        auto& phiHi = b.emit(IrOpcode::Phi, IrType::U32, {});
        phiHi.AddPhiOperand(&left, lhi);
        phiHi.AddPhiOperand(&right, rhi);
        maskLo = &phiLo;
        maskHi = &phiHi;
    } else {
        auto& truthy = b.emit(IrOpcode::INotEqual32, IrType::Bool, {el.value->Type() == IrType::U32 ? el.value : &b.unknown(), &b.constant(0u)});
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::Vec4U32, {&truthy});
        maskLo = &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)});
        maskHi = &b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(1u)});
    }
    auto& lsbLo = b.emit(IrOpcode::FindILsb32, IrType::U32, {maskLo});
    IrValue* anyLo = test32(maskLo);
    IrValue* fallback = &b.constant(fallbackConstant);
    if (!loOnly) {
        auto& lsbHi = b.emit(IrOpcode::FindILsb32, IrType::U32, {maskHi});
        IrValue* anyHi = test32(maskHi);
        auto& hiPlus = b.emit(IrOpcode::IAdd32, IrType::U32, {&lsbHi, &b.constant(hiOffset)});
        fallback = &b.emit(IrOpcode::SelectU32, IrType::U32, {anyHi, &hiPlus, &b.constant(fallbackConstant)});
    }
    auto& elect = b.emit(IrOpcode::SelectU32, IrType::U32, {anyLo, &lsbLo, fallback});
    el.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {el.value, &elect});
    b.keep(*el.read);
    return el;
}

}

int main() {

    bool passed = true;

    passed &= run("a lane value stored inside a branch reaches the read after the merge through a phi", [] {
        auto spill = SpillWrittenInBranch(false, true);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || spill.read->Opcode() != IrOpcode::Identity) return false;
        const IrValue* phi = spill.read->Argument(0);
        if (!phi->IsPhi() || phi->Parent() != spill.read->Parent() || phi->ArgumentCount() != 2u) return false;
        bool phiBeforeEveryNonPhi = false;
        bool sawNonPhi = false;
        for (const IrValue* instruction : phi->Parent()->Instructions()) {
            if (!instruction->IsPhi()) sawNonPhi = true;
            if (instruction == phi) {
                phiBeforeEveryNonPhi = !sawNonPhi;
                break;
            }
        }
        if (!phiBeforeEveryNonPhi) return false;
        bool stored = false;
        bool undefined = false;
        for (std::size_t index = 0; index < phi->ArgumentCount(); index++) {
            const IrValue* operand = phi->Argument(index);
            stored = stored || (operand == spill.stored && operand->Parent() == phi->PhiBlock(index));
            undefined = undefined || (operand->Opcode() == IrOpcode::UndefU32 && operand->Parent() == &spill.b.program.EntryBlock());
        }
        return stored && undefined;
    });

    passed &= run("a lane value computed before the branch replaces the read after the merge", [] {
        auto spill = SpillWrittenInBranch(true);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 64u, 64u);
        return stats.rewrittenReads == 1u && spill.read->Opcode() == IrOpcode::Identity && spill.read->Argument(0) == spill.stored;
    });

    passed &= run("a value loaded from user data in every loop iteration replaces the read of its lane", [] {
        auto spill = SpillWrittenInSomeIterations(false, true);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 64u, 64u);
        return stats.rewrittenReads == 1u && spill.read->Opcode() == IrOpcode::Identity && spill.read->Argument(0) == spill.stored;
    });

    passed &= run("a loop read before its same-block store uses the preceding iteration value", [] {
        Builder b;
        IrBlock& entry = *b.block;
        IrBlock& loop = b.newBlock();
        IrBlock& exit = b.newBlock();
        entry.AddBranch(&loop);
        loop.AddBranch(&loop);
        loop.AddBranch(&exit);
        auto& initial = b.unknown();
        b.block = &loop;
        auto& slot = b.emit(IrOpcode::Phi, IrType::U32, {});
        slot.AddPhiOperand(&entry, &initial);
        auto& read = b.emit(IrOpcode::ReadLane, IrType::U32, {&slot, &b.constant(5u)});
        b.keep(read);
        auto& stored = b.unknown();
        auto& written = b.emit(IrOpcode::WriteLane, IrType::U32, {&stored, &b.constant(5u), &slot});
        slot.AddPhiOperand(&loop, &written);

        const auto stats = ReadLaneEliminator{}.Eliminate(b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || read.Opcode() != IrOpcode::Identity) return false;
        const IrValue* reaching = read.Argument(0);
        if (!reaching->IsPhi() || reaching->Parent() != &loop || reaching->ArgumentCount() != 2u) return false;
        bool entryUndefined = false;
        bool backedgeStore = false;
        for (std::size_t index = 0; index < reaching->ArgumentCount(); index++) {
            const IrValue* operand = reaching->Argument(index);
            entryUndefined = entryUndefined || (reaching->PhiBlock(index) == &entry && operand->Opcode() == IrOpcode::UndefU32);
            backedgeStore = backedgeStore || (reaching->PhiBlock(index) == &loop && operand == &stored);
        }
        return entryUndefined && backedgeStore;
    });

    passed &= run("a lane written in some loop iterations keeps the value of the last write", [] {
        auto spill = SpillWrittenInSomeIterations(false);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || spill.read->Opcode() != IrOpcode::Identity) return false;
        const IrValue* merged = spill.read->Resolve();
        if (!merged->IsPhi() || merged->Parent() != spill.merge || incoming(*merged, spill.then) != spill.stored) return false;
        const IrValue* carried = incoming(*merged, spill.loop);
        return carried != nullptr && carried->IsPhi() && carried->Parent() == spill.loop && incoming(*carried, spill.merge) == merged;
    });

    passed &= run("a lane written under a select in some loop iterations is read from the register", [] {
        auto spill = SpillWrittenInSomeIterations(true);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && spill.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("a lane whose register passes thousands of selects keeps its only scalar", [] {
        for (const std::size_t selects : {8u, 3000u, 30000u}) {
            auto spill = SpillBehindSelects(selects, true);
            const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 32u, 32u);
            if (stats.rewrittenReads != 1u || spill.read->Opcode() != IrOpcode::Identity || spill.read->Argument(0) != spill.stored) return false;
        }
        return true;
    });

    passed &= run("a lane behind more selects than the search visits is read from the register", [] {
        auto spill = SpillBehindSelects(40000u, true);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 32u, 32u);
        return stats.rewrittenReads == 0u && spill.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("a lane whose register is selected from an unspilled value is read from the register", [] {
        auto spill = SpillBehindSelects(1u, false);
        const auto stats = ReadLaneEliminator{}.Eliminate(spill.b.program, 32u, 32u);
        return stats.rewrittenReads == 0u && spill.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election readlane whose ballot is in a different block than the read is not rewritten", [] {
        auto el = electionRead(false, false);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election readlane over ballot masks in the same block rewrites to readfirstlane of the participation mask", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || el.read->Opcode() != IrOpcode::Identity) return false;
        const IrValue* rfl = el.read->Argument(0)->Resolve();
        if (rfl->Opcode() != IrOpcode::ReadFirstLane || rfl->ArgumentCount() != 2u) return false;
        if (rfl->Argument(0)->Resolve() != el.value->Resolve()) return false;
        return rfl->Argument(1)->Resolve()->Type() == IrType::Bool;
    });

    passed &= run("an election readlane over phi-accumulated ballot masks is not rewritten", [] {
        auto el = electionRead(true, false);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election readlane with a per-lane contaminated mask is not rewritten", [] {
        auto el = electionRead(false, true);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("a computed selector that is not an election is not rewritten", [] {
        Builder b;
        auto& value = b.unknown();
        auto& lane = b.unknown();
        auto& selector = b.emit(IrOpcode::IAdd32, IrType::U32, {&lane, &b.constant(1u)});
        auto& read = b.emit(IrOpcode::ReadLane, IrType::U32, {&value, &selector});
        b.keep(read);
        const auto stats = ReadLaneEliminator{}.Eliminate(b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && read.Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election readlane use in the memory read offset two levels below the descriptor is rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::U32);
        auto& b = el.b;
        auto& scaled = b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {el.read, &b.constant(4u)});
        auto& base = b.unknown();
        auto& offset = b.emit(IrOpcode::IAdd32, IrType::U32, {&scaled, &base});
        auto& heap = b.unknown();
        auto& memoryRead = b.emit(IrOpcode::ReadConstBuffer, IrType::U32, {&heap, &offset});
        auto& descriptorIndex = b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {&memoryRead, &b.constant(5u)});
        auto& descriptorOffset = b.emit(IrOpcode::IAdd32, IrType::U32, {&descriptorIndex, &base});
        auto& descriptorRead = b.emit(IrOpcode::ReadConstBuffer, IrType::U32, {&heap, &descriptorOffset});
        b.keep(descriptorRead);
        const auto stats = ReadLaneEliminator{}.Eliminate(b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || el.read->Opcode() != IrOpcode::Identity) return false;
        const IrValue* rfl = el.read->Argument(0)->Resolve();
        if (rfl->Opcode() != IrOpcode::ReadFirstLane) return false;
        return scaled.Argument(0)->Resolve() == rfl && scaled.Argument(0)->Resolve()->Opcode() == IrOpcode::ReadFirstLane;
    });


    passed &= run("a wave32 election readlane on a 32-wide host rewrites to readfirstlane", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 32u, 32u);
        return stats.rewrittenReads == 1u && el.read->Opcode() == IrOpcode::Identity && el.read->Argument(0)->Resolve()->Opcode() == IrOpcode::ReadFirstLane;
    });

    passed &= run("a wave32 election readlane on a single-lane host is not rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 32u, 1u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("a wave64 election readlane on a 32-wide host is not rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 32u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election readlane over masks phi-merged from divergent branch ballots is not rewritten", [] {
        auto el = electionShaped(false, true, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("a lo-only election readlane with the 0xffffffff fallback rewrites to readfirstlane", [] {
        auto el = electionShaped(true, false, 0xffffffffu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 1u && el.read->Opcode() == IrOpcode::Identity && el.read->Argument(0)->Resolve()->Opcode() == IrOpcode::ReadFirstLane;
    });

    passed &= run("an election readlane of a non-u32 value is not rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, false, IrType::F32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u;
    });

    passed &= run("an election shape with the wrong fallback constant is not rewritten", [] {
        auto el = electionShaped(false, false, 0xfffffffeu, 32u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election shape with the wrong high-half offset is not rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 31u, false, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });

    passed &= run("an election shape with an iequal mask test is not rewritten", [] {
        auto el = electionShaped(false, false, 0xffffffffu, 32u, true, IrType::U32);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        return stats.rewrittenReads == 0u && el.read->Opcode() == IrOpcode::ReadLane;
    });


    passed &= run("an election readlane with a false-everywhere ballot predicate rewrites with the last-lane sentinel", [] {
        Election el;
        auto& b = el.b;
        el.value = &b.unknown();
        auto& falsehood = b.emit(IrOpcode::IEqual32, IrType::Bool, {&b.constant(0u), &b.constant(1u)});
        auto& ballot = b.emit(IrOpcode::Ballot, IrType::Vec4U32, {&falsehood});
        auto& maskLo = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(0u)});
        auto& maskHi = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&ballot, &b.constant(1u)});
        auto& lsbLo = b.emit(IrOpcode::FindILsb32, IrType::U32, {&maskLo});
        auto& lsbHi = b.emit(IrOpcode::FindILsb32, IrType::U32, {&maskHi});
        auto& anyLo = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&maskLo, &b.constant(0u)});
        auto& anyHi = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&maskHi, &b.constant(0u)});
        auto& hiPlus = b.emit(IrOpcode::IAdd32, IrType::U32, {&lsbHi, &b.constant(32u)});
        auto& inner = b.emit(IrOpcode::SelectU32, IrType::U32, {&anyHi, &hiPlus, &b.constant(0xffffffffu)});
        auto& elect = b.emit(IrOpcode::SelectU32, IrType::U32, {&anyLo, &lsbLo, &inner});
        el.read = &b.emit(IrOpcode::ReadLane, IrType::U32, {el.value, &elect});
        b.keep(*el.read);
        const auto stats = ReadLaneEliminator{}.Eliminate(el.b.program, 64u, 64u);
        if (stats.rewrittenReads != 1u || el.read->Opcode() != IrOpcode::Identity) return false;
        if (el.read->Argument(0)->Resolve()->Opcode() != IrOpcode::ReadFirstLane) return false;
        bool sentinel = false;
        for (const IrValue* instruction : el.read->Parent()->Instructions()) {
            if (instruction->Opcode() != IrOpcode::IEqual32 || instruction->ArgumentCount() != 2u) continue;
            const IrValue* right = instruction->Argument(1)->Resolve();
            if (right->HasImmediate() && right->ImmediateU32() == 63u) sentinel = true;
        }
        return sentinel;
    });

    if (!passed) return 1;
    std::puts("read lane elimination tests passed");
    return 0;
}
