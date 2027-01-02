#include "prx/libSceIcu/BreakIterator.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfTextBreakIteratorExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "tests/GuardedBuffer.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using namespace NKWebKit::WtfAbi;

constexpr int Done = -1;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

StringView View(std::string_view text) {
    return {text.data(), static_cast<unsigned>(text.size()), true};
}

StringView View(std::u16string_view text) {
    return {text.data(), static_cast<unsigned>(text.size()), false};
}

std::vector<int> Boundaries(void* iterator) {
    std::vector<int> boundaries;
    for (int offset = ubrk_first(iterator); offset != Done; offset = ubrk_next(iterator)) boundaries.push_back(offset);
    return boundaries;
}

std::vector<int> BackwardBoundaries(void* iterator) {
    std::vector<int> boundaries;
    for (int offset = ubrk_last(iterator); offset != Done; offset = ubrk_previous(iterator)) boundaries.insert(boundaries.begin(), offset);
    return boundaries;
}

void TestWords() {
    UBreakIterator* narrow = _ZN3WTF17wordBreakIteratorENS_10StringViewE(View(std::string_view("Hello, can't stop.")));
    const std::vector<int> words{0, 5, 6, 7, 12, 13, 17, 18};
    Require(Boundaries(narrow) == words, "8-bit words");
    Require(BackwardBoundaries(narrow) == words, "8-bit words backward");
    UBreakIterator* wide = _ZN3WTF17wordBreakIteratorENS_10StringViewE(View(std::u16string_view(u"Hello, can't stop.")));
    Require(wide == narrow, "one word iterator is shared");
    Require(Boundaries(wide) == words, "16-bit words");
    ubrk_first(wide);
    Require(ubrk_next(wide) == 5 && _ZN3WTF15isWordTextBreakEP14UBreakIterator(wide), "a word has a rule status");
    Require(ubrk_next(wide) == 6 && !_ZN3WTF15isWordTextBreakEP14UBreakIterator(wide), "punctuation has none");
    Require(!_ZN3WTF17wordBreakIteratorENS_10StringViewE({nullptr, 0, true}), "a null 8-bit string is rejected");
}

void TestSentences() {
    const std::string text = "One sentence here. And a second one? Yes.";
    UBreakIterator* iterator = _ZN3WTF21sentenceBreakIteratorENS_10StringViewE(View(text));
    Require(Boundaries(iterator) == std::vector<int>{0, 19, 37, 41}, "8-bit sentences");
    Require(BackwardBoundaries(iterator) == std::vector<int>{0, 19, 37, 41}, "8-bit sentences backward");
    Require(ubrk_following(iterator, 20) == 37 && ubrk_preceding(iterator, 37) == 19, "random access across chunks");
}

std::vector<int> PositionsFrom(UBreakIterator* iterator, int index) {
    std::vector<int> positions;
    for (const auto move : {&ubrk_preceding, &ubrk_following}) {
        positions.push_back(move(iterator, index));
        positions.push_back(ubrk_current(iterator));
        positions.push_back(ubrk_previous(iterator));
        positions.push_back(ubrk_next(iterator));
    }
    positions.push_back(ubrk_isBoundary(iterator, index));
    positions.push_back(ubrk_current(iterator));
    return positions;
}

void TestPositionsOutsideTheText() {
    const std::string_view all = "ab cd. Ef gh, ij klm nopqrs tuv wx yz one two";
    for (const int length : {0, 1, 3, 15, 16, 17, 40}) {
        GuardedBuffer memory;
        auto* characters = memory.Front<char>();
        std::copy_n(all.data(), length, characters);
        const std::u16string wide(all.begin(), all.begin() + length);
        for (const int index : {std::numeric_limits<int>::min(), -100000, -17, -16, -1, 0, length - 1, length, length + 1, length + 16, length + 17, std::numeric_limits<int>::max()}) {
            const auto narrowPositions = PositionsFrom(_ZN3WTF17wordBreakIteratorENS_10StringViewE(View(std::string_view(characters, static_cast<std::size_t>(length)))), index);
            const auto widePositions = PositionsFrom(_ZN3WTF17wordBreakIteratorENS_10StringViewE(View(std::u16string_view(wide))), index);
            Require(narrowPositions == widePositions, "index " + std::to_string(index) + " in " + std::to_string(length) + " characters");
        }
    }
}

template<typename Impl>
Impl* MakeImpl(const StringView& string, unsigned index, unsigned indexEnd) {
    void* storage = _ZN3WTF10fastMallocEm(sizeof(Impl));
    if constexpr (std::is_same_v<Impl, GraphemeClusterIteratorImpl610>)
        return new (storage) Impl{&string, {}, index, indexEnd};
    else
        return new (storage) Impl{string, {}, index, indexEnd};
}

template<typename Impl>
GraphemeClusterIterator MakeIterator(const StringView& string, unsigned index) {
    auto* impl = MakeImpl<Impl>(string, index, 0);
    if (string.data) {
        _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&impl->iterator.value, string);
        impl->iterator.hasValue = true;
        impl->indexEnd = index == string.length ? index : static_cast<unsigned>(ubrk_following(impl->iterator.value.iterator, static_cast<int>(index)));
    }
    return {impl};
}

template<typename Impl>
void TestIncrementWithoutAnIterator() {
    const StringView string = View("abc");
    auto* impl = MakeImpl<Impl>(string, 1, 3);
    GraphemeClusterIterator iterator{impl};
    _ZN3WTF10StringView16GraphemeClusters8IteratorppEv(&iterator);
    Require(impl->index == 3 && impl->indexEnd == 0, "an increment without a break iterator ends at 0");
    _ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev(&iterator);
}

template<typename Impl>
std::vector<unsigned> ClusterLengths(StringView string) {
    std::vector<unsigned> lengths;
    GraphemeClusterIterator made = MakeIterator<Impl>(string, 0);
    GraphemeClusterIterator iterator;
    _ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_(&iterator, &made);
    Require(!made.impl, "moving empties the source");
    _ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev(&made);
    GraphemeClusterIterator end = MakeIterator<Impl>(string, string.length);
    const char* expected = static_cast<const char*>(string.data);
    while (!_ZNK3WTF10StringView16GraphemeClusters8IteratoreqERKS2_(&iterator, &end)) {
        const StringView cluster = _ZNK3WTF10StringView16GraphemeClusters8IteratordeEv(&iterator);
        Require(cluster.data == expected && cluster.is8Bit == string.is8Bit, "clusters follow each other");
        Require(cluster.length && cluster.length <= string.length, "increment consumes a cluster");
        expected += cluster.length * (string.is8Bit ? 1 : 2);
        lengths.push_back(cluster.length);
        Require(_ZN3WTF10StringView16GraphemeClusters8IteratorppEv(&iterator) == &iterator, "increment returns the iterator");
    }
    _ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev(&iterator);
    _ZN3WTF10StringView16GraphemeClusters8IteratorD2Ev(&end);
    return lengths;
}

template<typename Impl>
void TestGraphemeDestruction() {
    const StringView string = View("ab");
    for (auto destroy : {&_ZN3WTF10StringView16GraphemeClusters8IteratorD1Ev, &_ZN3WTF10StringView16GraphemeClusters8IteratorD2Ev}) {
        auto iterator = MakeIterator<Impl>(string, 0);
        auto* cached = static_cast<Impl*>(iterator.impl)->iterator.value.iterator;
        destroy(&iterator);
        Require(!iterator.impl, "destruction clears the owner");
        NonSharedCharacterBreakIterator next;
        _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&next, string);
        Require(cached && next.iterator == cached, "grapheme destruction returns the character iterator to the cache");
        _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&next);
    }
}

template<typename Impl>
void TestGraphemeClusters() {
    TestIncrementWithoutAnIterator<Impl>();
    TestGraphemeDestruction<Impl>();
    Require(ClusterLengths<Impl>(View(std::string_view("a\r\nb"))) == std::vector<unsigned>{1, 2, 1}, "8-bit clusters");
    const std::u16string_view wide = u"e\u0301\U0001F469\u200D\U0001F4BB\U0001F1E9\U0001F1EAx";
    Require(ClusterLengths<Impl>(View(wide)) == std::vector<unsigned>{2, 5, 4, 1}, "16-bit clusters");
    Require(ClusterLengths<Impl>({nullptr, 0, true}).empty(), "a null string has no clusters");
    const std::string longText(1000, 'q');
    Require(ClusterLengths<Impl>(View(longText)).size() == 1000, "clusters across many chunks");
}

void TestCharacterIteratorReuse() {
    NonSharedCharacterBreakIterator first;
    _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&first, View(std::string_view("ab")));
    NonSharedCharacterBreakIterator second;
    _ZN3WTF31NonSharedCharacterBreakIteratorC2ENS_10StringViewE(&second, View(std::u16string_view(u"cd")));
    Require(first.iterator && second.iterator && first.iterator != second.iterator, "two live iterators are separate");
    UBreakIterator* cached = second.iterator;
    _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&first);
    _ZN3WTF31NonSharedCharacterBreakIteratorD2Ev(&second);
    NonSharedCharacterBreakIterator third;
    _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&third, View(std::string_view("ab")));
    Require(third.iterator == cached, "the last iterator is reused");
    _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&third);
    NonSharedCharacterBreakIterator rejected;
    _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&rejected, {nullptr, 0, true});
    Require(!rejected.iterator, "a null 8-bit string gets no iterator");
    _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&rejected);
    NonSharedCharacterBreakIterator last;
    _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&last, View(std::string_view("ab")));
    Require(last.iterator == cached, "a rejected string does not lose the iterator");
    _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&last);
}

void TestThreads() {
    std::atomic<int> wrong{0};
    for (int round = 0; round < 4; ++round) {
        std::vector<std::thread> threads;
        for (int index = 0; index < 8; ++index) {
            threads.emplace_back([&wrong, index] {
                const std::string text(static_cast<std::size_t>(20 + index * 7), static_cast<char>('a' + index));
                for (int pass = 0; pass < 250; ++pass) {
                    NonSharedCharacterBreakIterator iterator;
                    _ZN3WTF31NonSharedCharacterBreakIteratorC1ENS_10StringViewE(&iterator, View(text));
                    int count = 0;
                    while (ubrk_next(iterator.iterator) != Done) ++count;
                    if (count != static_cast<int>(text.size())) ++wrong;
                    _ZN3WTF31NonSharedCharacterBreakIteratorD1Ev(&iterator);
                }
            });
        }
        for (std::thread& thread : threads) thread.join();
    }
    Require(!wrong, "threads never share a character iterator");
}

void TestCache() {
    TextBreakIteratorCache* cache = _ZN3WTF22TextBreakIteratorCache9singletonEv();
    Require(cache == _ZN3WTF22TextBreakIteratorCache9singletonEv(), "one cache");
    Require(sizeof(cache->inlineBuffer) == 2 * 48 && cache->buffer == cache->inlineBuffer && cache->capacity == 2 && !cache->size, "an empty cache with room for two entries of the largest form");
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0);
        TestWords();
        TestSentences();
        TestPositionsOutsideTheText();
        for (auto sdk : {0x01000000u, 0x03000000u, 0x05ffffffu}) {
            ProgramSdkVersion::Set(sdk);
            TestGraphemeClusters<GraphemeClusterIteratorImpl610>();
        }
        for (auto sdk : {0x06000000u, 0x09000000u, 0u}) {
            ProgramSdkVersion::Set(sdk);
            TestGraphemeClusters<GraphemeClusterIteratorImpl>();
        }
        TestCharacterIteratorReuse();
        TestThreads();
        TestCache();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "WTF text break iterator tests passed\n";
    return 0;
}
