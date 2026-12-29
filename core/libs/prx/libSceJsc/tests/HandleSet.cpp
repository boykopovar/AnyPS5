#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <random>
#include <stdexcept>

using Jsc::HandleAbi::HandleNode;
using Jsc::HandleAbi::HandleNodeList;
using Jsc::HandleAbi::HandleSet;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "HandleSet check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

constexpr std::uint64_t Empty = 0;
constexpr std::uint64_t Cell = 0x7f0012345670ull;
constexpr std::uint64_t OtherCell = 0x7f0012345680ull;
constexpr std::uint64_t Int32 = 0xfffe00000000002aull;
constexpr std::uint64_t Double = 0x0002000000000000ull;
constexpr std::uint64_t Undefined = 0xaull;

void Init(HandleNodeList& list) {
    list.headSentinel = {0, nullptr, &list.tailSentinel};
    list.tailSentinel = {0, &list.headSentinel, nullptr};
}

void Push(HandleNodeList& list, HandleNode* node) {
    node->prev = &list.headSentinel;
    node->next = list.headSentinel.next;
    list.headSentinel.next->prev = node;
    list.headSentinel.next = node;
}

bool Contains(HandleNodeList& list, const HandleNode* node) {
    for (HandleNode* it = list.headSentinel.next; it != &list.tailSentinel; it = it->next) {
        if (it->next->prev != it) return false;
        if (it == node) return true;
    }
    return false;
}

void Barrier(HandleSet& set, HandleNode& node, std::uint64_t value) {
    _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, &node.value, &value);
    node.value = value;
}

template<typename F> bool Throws(F function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestMovesBetweenLists() {
    HandleSet set{};
    Init(set.strongList);
    Init(set.immediateList);
    HandleNode a{Empty, nullptr, nullptr};
    HandleNode b{Empty, nullptr, nullptr};
    Push(set.immediateList, &a);
    Push(set.immediateList, &b);

    Barrier(set, a, Cell);
    Require(Contains(set.strongList, &a) && !Contains(set.immediateList, &a));
    Require(Contains(set.immediateList, &b));
    Require(set.strongList.headSentinel.next == &a);

    HandleNode* prev = a.prev;
    HandleNode* next = a.next;
    Barrier(set, a, OtherCell);
    Require(a.prev == prev && a.next == next);

    Barrier(set, a, Int32);
    Require(Contains(set.immediateList, &a) && !Contains(set.strongList, &a));
    Require(set.immediateList.headSentinel.next == &a);

    Barrier(set, a, Double);
    Require(Contains(set.immediateList, &a));
    Barrier(set, a, Undefined);
    Require(Contains(set.immediateList, &a));

    Barrier(set, b, Cell);
    Barrier(set, a, Cell);
    Require(set.strongList.headSentinel.next == &a && a.next == &b && b.next == &set.strongList.tailSentinel);
    Require(set.strongList.tailSentinel.prev == &b);

    Barrier(set, a, Empty);
    Require(Contains(set.immediateList, &a) && Contains(set.strongList, &b) && !Contains(set.strongList, &a));
    Require(set.strongList.headSentinel.next == &b && b.prev == &set.strongList.headSentinel);
    Require(set.immediateList.headSentinel.next == &a && a.next == &set.immediateList.tailSentinel);
}

void TestEmptyToImmediate() {
    HandleSet set{};
    Init(set.strongList);
    Init(set.immediateList);
    HandleNode node{Empty, nullptr, nullptr};
    Push(set.immediateList, &node);
    Barrier(set, node, Int32);
    Require(Contains(set.immediateList, &node) && set.immediateList.headSentinel.next == &node);
}

struct CircularSet {
    static constexpr std::size_t StrongOffset = 24;
    static constexpr std::size_t ImmediateOffset = 48;

    alignas(8) unsigned char bytes[80];
    HandleNode* behind[8];
    HandleNode decoy{Int32, nullptr, nullptr};

    CircularSet() {
        std::memset(bytes, 0, sizeof(bytes));
        for (std::size_t offset : {StrongOffset, ImmediateOffset}) *List(offset) = {Empty, List(offset), List(offset)};
        for (HandleNode*& pointer : behind) pointer = &decoy;
    }

    HandleNode* List(std::size_t offset) { return reinterpret_cast<HandleNode*>(bytes + offset); }

    void Push(HandleNode* node) {
        HandleNode* list = List(ImmediateOffset);
        node->prev = list;
        node->next = list->next;
        list->next->prev = node;
        list->next = node;
    }

    void Write(HandleNode& node, std::uint64_t value) {
        _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(reinterpret_cast<HandleSet*>(bytes), &node.value, &value);
        node.value = value;
    }

    bool Holds(std::size_t offset, const std::deque<HandleNode*>& nodes) {
        HandleNode* previous = List(offset);
        for (HandleNode* node : nodes) {
            if (previous->next != node || node->prev != previous) return false;
            previous = node;
        }
        return previous->next == List(offset) && List(offset)->prev == previous;
    }

    bool OutsideIsUntouched() const {
        return std::all_of(std::begin(behind), std::end(behind), [this](const HandleNode* pointer) { return pointer == &decoy; })
            && decoy.value == Int32 && !decoy.prev && !decoy.next;
    }
};

void TestCircularLists() {
    CircularSet set;
    HandleNode a{Empty, nullptr, nullptr};
    HandleNode b{Empty, nullptr, nullptr};
    set.Push(&a);
    set.Push(&b);
    set.Write(a, Cell);
    Require(set.Holds(CircularSet::StrongOffset, {&a}) && set.Holds(CircularSet::ImmediateOffset, {&b}));
    set.Write(b, OtherCell);
    Require(set.Holds(CircularSet::StrongOffset, {&b, &a}) && set.Holds(CircularSet::ImmediateOffset, {}));
    Require(set.OutsideIsUntouched());
    set.Write(a, Int32);
    Require(set.OutsideIsUntouched());
    Require(set.Holds(CircularSet::StrongOffset, {&b}) && set.Holds(CircularSet::ImmediateOffset, {&a}));
    set.Write(a, Empty);
    Require(set.Holds(CircularSet::ImmediateOffset, {&a}));
}

void TestCircularListsAgainstModel() {
    CircularSet set;
    HandleNode nodes[6]{};
    std::deque<HandleNode*> strong;
    std::deque<HandleNode*> immediate;
    for (HandleNode& node : nodes) {
        set.Push(&node);
        immediate.push_front(&node);
    }
    constexpr std::uint64_t values[] = {Empty, Cell, OtherCell, Int32, Double, Undefined};
    const auto isStrong = [](std::uint64_t value) { return value == Cell || value == OtherCell; };
    std::mt19937 random(1);
    for (int step = 0; step < 5000; ++step) {
        HandleNode& node = nodes[random() % 6];
        const std::uint64_t value = values[random() % 6];
        if (!value != !node.value || isStrong(value) != isStrong(node.value)) {
            std::erase(isStrong(node.value) ? strong : immediate, &node);
            (isStrong(value) ? strong : immediate).push_front(&node);
        }
        set.Write(node, value);
        Require(set.OutsideIsUntouched());
        Require(set.Holds(CircularSet::StrongOffset, strong) && set.Holds(CircularSet::ImmediateOffset, immediate));
    }
}

void TestInvalidArguments() {
    HandleSet set{};
    Init(set.strongList);
    Init(set.immediateList);
    HandleNode node{Empty, nullptr, nullptr};
    const std::uint64_t value = Cell;
    Require(Throws([&] { _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(nullptr, &node.value, &value); }));
    Require(Throws([&] { _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, nullptr, &value); }));
    Require(Throws([&] { _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, &node.value, nullptr); }));
    Require(Throws([&] { _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, &node.value, &value); }));
    const std::uint64_t empty = Empty;
    _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, &node.value, &empty);
    Require(!node.prev && !node.next);
    Require(Throws([&] {
        _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, reinterpret_cast<std::uint64_t*>(std::uintptr_t{0x10}), &value);
    }));
    Require(Throws([&] {
        _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(&set, &node.value, reinterpret_cast<const std::uint64_t*>(std::uintptr_t{0x10}));
    }));
    {
        HandleNode pushed{Empty, nullptr, nullptr};
        Push(set.immediateList, &pushed);
        Require(Throws([&] {
            _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(reinterpret_cast<HandleSet*>(std::uintptr_t{0x10}), &pushed.value, &value);
        }));
    }
    {
        HandleSet destination{};
        Init(destination.strongList);
        Init(destination.immediateList);
        HandleNode moved{Empty, nullptr, nullptr};
        Push(destination.immediateList, &moved);
        destination.strongList.headSentinel.next = reinterpret_cast<HandleNode*>(std::uintptr_t{0x10});
        Require(Throws([&] { Barrier(destination, moved, Cell); }));
        Require(destination.immediateList.headSentinel.next == &moved &&
            moved.prev == &destination.immediateList.headSentinel && moved.next == &destination.immediateList.tailSentinel &&
            destination.immediateList.tailSentinel.prev == &moved && moved.value == Empty);
        Require(destination.strongList.headSentinel.next == reinterpret_cast<HandleNode*>(std::uintptr_t{0x10}));
    }
}

} // namespace

int main() {
    TestMovesBetweenLists();
    TestEmptyToImmediate();
    TestCircularLists();
    TestCircularListsAgainstModel();
    TestInvalidArguments();
    std::puts("HandleSet tests passed");
    return 0;
}
