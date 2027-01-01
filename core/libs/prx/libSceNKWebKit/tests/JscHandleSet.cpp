#include "JscHandleSupport.hpp"

#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

using namespace InspectorTest;

namespace {

HandleNode* NodeAt(HandleBlock* block, std::size_t index) {
    return reinterpret_cast<HandleNode*>(block + 1) + index;
}

void CheckFreeNodes(const HandleNode* node, HandleBlock* block, const HandleNode* tail) {
    for (std::size_t i = 0; i < HandlesPerBlock; ++i) {
        Require(node == NodeAt(block, i) && !node->prev && !node->value);
        node = node->next;
    }
    Require(node == tail);
}

void CheckGrow() {
    context = "grow";
    int vm = 0;
    HandleSet handles{};
    handles.vm = &vm;
    _ZN3JSC9HandleSet4growEv(&handles);
    HandleBlock* const first = handles.firstBlock;
    Require(first && handles.lastBlock == first && !first->prev && !first->next && first->handleSet == &handles);
    Require(!(reinterpret_cast<std::uintptr_t>(first) % 4096) && HandlesPerBlock == 169);
    CheckFreeNodes(handles.freeList, first, nullptr);

    HandleNode* const remaining = NodeAt(first, HandlesPerBlock - 1);
    handles.freeList = remaining;
    _ZN3JSC9HandleSet4growEv(&handles);
    HandleBlock* const second = handles.lastBlock;
    Require(handles.firstBlock == first && second != first && first->next == second && second->prev == first && !second->next);
    CheckFreeNodes(handles.freeList, second, remaining);
    handles.freeList = nullptr;
    _ZN3JSC9HandleSet4growEv(&handles);
    HandleBlock* const third = handles.lastBlock;
    Require(handles.firstBlock == first && !first->prev && first->next == second && second->prev == first && second->next == third);
    Require(third != first && third != second && third->prev == second && !third->next && third->handleSet == &handles);
    CheckFreeNodes(handles.freeList, third, nullptr);
    Require(handles.vm == &vm && !handles.strongList.next && !handles.strongList.prev && !handles.immediateList.next && !handles.immediateList.prev);
    _ZN3WTF15fastAlignedFreeEPv(third);
    _ZN3WTF15fastAlignedFreeEPv(second);
    _ZN3WTF15fastAlignedFreeEPv(first);
}

void CheckVersions() {
    context = "versions";
    using NKWebKit::JscAbi::Strong;
    for (const std::uint32_t version : {0x05ffffffu, 0x06000000u, 0x08ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(0);
        Handles handles;
        const Slot slot = handles.Make(FirstCell);
        const Slot otherSlot = handles.Make(SecondCell);
        const std::size_t freeCount = handles.FreeCount();
        Strong filled;
        filled.slot = slot;
        Strong other;
        other.slot = otherSlot;
        Strong empty;
        ProgramSdkVersion::Set(version);
        Strong copyOfEmpty(empty);
        copyOfEmpty = empty;
        Require(!copyOfEmpty.slot);
        if (version < 0x06000000 || version >= 0x09000000) {
            RequireStop([&handles] { _ZN3JSC9HandleSet4growEv(&handles.set); }, "_ZN3JSC9HandleSet4growEv");
            RequireStop([&filled] { const Strong copy(filled); }, "JSC::HandleSet of another WebKit than 613");
            RequireStop([&] { empty = filled; }, "JSC::HandleSet of another WebKit than 613");
            RequireStop([&] { filled = empty; }, "JSC::HandleSet of another WebKit than 613");
            RequireStop([&] { filled = other; }, "JSC::HandleSet of another WebKit than 613");
            Require(filled.slot == slot && !empty.slot && *slot == FirstCell && handles.set.firstBlock == handles.set.lastBlock);
            Require(handles.FreeCount() == freeCount && handles.Listed() == Values({SecondCell, FirstCell}));
        } else {
            _ZN3JSC9HandleSet4growEv(&handles.set);
            Require(handles.FreeCount() == freeCount + HandlesPerBlock);
            const Strong copy(filled);
            filled = other;
            Require(copy.Get() == FirstCell && filled.Get() == SecondCell && handles.Listed().size() == 3);
        }
        ProgramSdkVersion::Set(0);
    }
}

void CheckNullObjects() {
    RequireThrows<std::invalid_argument>([] { _ZN3JSC9HandleSet4growEv(nullptr); });
}

}  // namespace

int main() {
    ProgramSdkVersion::Set(0);
    RunTests({&CheckGrow, &CheckVersions, &CheckNullObjects});
    std::puts("JSC handle set passed");
}
