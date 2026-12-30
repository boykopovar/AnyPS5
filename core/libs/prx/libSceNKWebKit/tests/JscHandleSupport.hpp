#pragma once

#include "InspectorTestSupport.hpp"

#include <utility>

namespace InspectorTest {

using NKWebKit::JscAbi::HandleBlock;
using NKWebKit::JscAbi::HandleBlockSize;
using NKWebKit::JscAbi::HandleNode;
using NKWebKit::JscAbi::HandleSet;
using NKWebKit::JscAbi::HandlesPerBlock;

using Slot = std::uint64_t*;
using Values = std::vector<std::uint64_t>;

inline constexpr std::uint64_t FirstCell = 0x100010;
inline constexpr std::uint64_t SecondCell = 0x100020;
inline constexpr std::uint64_t ThirdCell = 0x100040;
inline constexpr std::uint64_t JsUndefinedValue = 0xa;
inline constexpr std::uint64_t JsIntegerValue = 0xfffe000000000007;

struct Handles {
    HandleSet set{};

    Handles() {
        set.strongList = {0, &set.strongList, &set.strongList};
        set.immediateList = {0, &set.immediateList, &set.immediateList};
        _ZN3JSC9HandleSet4growEv(&set);
    }
    Handles(const Handles&) = delete;
    Handles& operator=(const Handles&) = delete;
    ~Handles() {
        while (set.firstBlock) {
            HandleBlock* const next = set.firstBlock->next;
            _ZN3WTF15fastAlignedFreeEPv(set.firstBlock);
            set.firstBlock = next;
        }
    }

    Slot Make(std::uint64_t cell) { return MakeIn(set.strongList, cell); }
    Slot MakeImmediate(std::uint64_t value) { return MakeIn(set.immediateList, value); }

    Values Listed() const { return ValuesOf(set.strongList); }
    Values Immediates() const { return ValuesOf(set.immediateList); }

    std::size_t FreeCount() const {
        std::size_t count = 0;
        for (const HandleNode* node = set.freeList; node; node = node->next) ++count;
        return count;
    }

    void RequireUnused(std::source_location location = std::source_location::current()) {
        std::size_t blocks = 0;
        for (const HandleBlock* block = set.firstBlock; block; block = block->next) ++blocks;
        Require(Listed().empty() && Immediates().empty() && FreeCount() == blocks * HandlesPerBlock, location);
    }

private:
    Slot MakeIn(HandleNode& sentinel, std::uint64_t value) {
        HandleNode* const node = set.freeList;
        set.freeList = node->next;
        *node = {value, &sentinel, sentinel.next};
        node->next->prev = node;
        sentinel.next = node;
        return &node->value;
    }

    static Values ValuesOf(const HandleNode& sentinel) {
        Values values;
        const HandleNode* previous = &sentinel;
        for (const HandleNode* node = sentinel.next; node != &sentinel; node = node->next) {
            Require(node->prev == previous);
            values.push_back(node->value);
            previous = node;
        }
        Require(sentinel.prev == previous && !sentinel.value);
        return values;
    }
};

}  // namespace InspectorTest
