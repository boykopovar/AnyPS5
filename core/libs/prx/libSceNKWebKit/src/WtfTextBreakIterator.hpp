#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>

struct UBreakIterator;

namespace NKWebKit::WtfAbi {

struct NonSharedCharacterBreakIterator {
    UBreakIterator* iterator;
};

struct OptionalCharacterBreakIterator {
    NonSharedCharacterBreakIterator value;
    bool hasValue;
};

struct OptionalCharacterBreakIterator610 {
    bool hasValue;
    NonSharedCharacterBreakIterator value;
};

struct GraphemeClusterIteratorImpl610 {
    const StringView* string;
    OptionalCharacterBreakIterator610 iterator;
    unsigned index;
    unsigned indexEnd;
};

struct GraphemeClusterIteratorImpl {
    StringView string;
    OptionalCharacterBreakIterator iterator;
    unsigned index;
    unsigned indexEnd;
};

struct GraphemeClusterIterator {
    void* impl;
};

struct TextBreakIteratorCache {
    void* buffer;
    unsigned capacity;
    unsigned size;
    alignas(8) unsigned char inlineBuffer[2 * 48];
};

static_assert(sizeof(NonSharedCharacterBreakIterator) == 8);
static_assert(sizeof(OptionalCharacterBreakIterator) == 16);
static_assert(sizeof(GraphemeClusterIteratorImpl610) == 32);
static_assert(offsetof(GraphemeClusterIteratorImpl610, iterator) == 8);
static_assert(offsetof(OptionalCharacterBreakIterator610, hasValue) == 0);
static_assert(offsetof(OptionalCharacterBreakIterator610, value) == 8);
static_assert(offsetof(GraphemeClusterIteratorImpl610, index) == 24);
static_assert(offsetof(GraphemeClusterIteratorImpl610, indexEnd) == 28);
static_assert(sizeof(GraphemeClusterIteratorImpl) == 40);
static_assert(offsetof(GraphemeClusterIteratorImpl, string) == 0);
static_assert(offsetof(GraphemeClusterIteratorImpl, iterator) == 16);
static_assert(offsetof(GraphemeClusterIteratorImpl, index) == 32);
static_assert(offsetof(GraphemeClusterIteratorImpl, indexEnd) == 36);
static_assert(sizeof(GraphemeClusterIterator) == 8);
static_assert(sizeof(TextBreakIteratorCache) == 112);
static_assert(offsetof(TextBreakIteratorCache, capacity) == 8);
static_assert(offsetof(TextBreakIteratorCache, size) == 12);
static_assert(offsetof(TextBreakIteratorCache, inlineBuffer) == 16);

}  // namespace NKWebKit::WtfAbi
