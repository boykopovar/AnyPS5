#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Set.hpp"
#include "prx/libSceIcu/UnicodeSetObject.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t WhiteSpace = 31;
constexpr std::int32_t High = 0x110000;
constexpr std::size_t SetSize = 200;
constexpr std::size_t IteratorSize = 64;

using Slot = const void*;
using Ranges = std::vector<std::pair<std::int32_t, std::int32_t>>;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "UnicodeSet object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "UnicodeSet object test failed: %s returned %lld, expected %lld\n", what, static_cast<long long>(actual),
                 static_cast<long long>(expected));
    std::abort();
}

template <typename TCall>
bool Rejects(TCall call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

struct alignas(8) SetMemory {
    unsigned char bytes[SetSize + 16];

    SetMemory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    bool CanaryIntact() const {
        for (std::size_t i = SetSize; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xa5) return false;
        return true;
    }

    std::uint8_t Flags() const {
        return bytes[32];
    }

    bool Frozen() const {
        const void* bmpSet = nullptr;
        const void* stringSpan = nullptr;
        std::memcpy(&bmpSet, bytes + 40, sizeof(bmpSet));
        std::memcpy(&stringSpan, bytes + 88, sizeof(stringSpan));
        return bmpSet != nullptr || stringSpan != nullptr;
    }
};

struct alignas(8) StringMemory {
    unsigned char bytes[64]{};
    std::u16string heap;

    explicit StringMemory(const std::u16string& text) {
        const auto length = static_cast<std::int32_t>(text.size());
        if (length <= 27) {
            const auto flags = static_cast<std::int16_t>((length << 5) | 2);
            std::memcpy(bytes + 8, &flags, sizeof(flags));
            std::memcpy(bytes + 10, text.data(), text.size() * sizeof(char16_t));
            return;
        }
        heap = text;
        const auto flags = static_cast<std::int16_t>(0xffe0 | 8);
        const char16_t* array = heap.data();
        std::memcpy(bytes + 8, &flags, sizeof(flags));
        std::memcpy(bytes + 12, &length, sizeof(length));
        std::memcpy(bytes + 16, &length, sizeof(length));
        std::memcpy(bytes + 24, &array, sizeof(array));
    }

    const void* get() const {
        return bytes;
    }
};

const Slot* Vtable(const void* object, std::size_t offset = 0) {
    const Slot* table = nullptr;
    std::memcpy(&table, static_cast<const unsigned char*>(object) + offset, sizeof(table));
    return table;
}

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index, std::size_t offset = 0) {
    return reinterpret_cast<TFunction>(const_cast<void*>(Vtable(object, offset)[index]));
}

Ranges RangesOf(const void* set) {
    Ranges ranges;
    const auto count = _ZNK6icu_6810UnicodeSet13getRangeCountEv_nid_postfix(set);
    for (std::int32_t i = 0; i < count; ++i)
        ranges.emplace_back(_ZNK6icu_6810UnicodeSet13getRangeStartEi_nid_postfix(set, i), _ZNK6icu_6810UnicodeSet11getRangeEndEi_nid_postfix(set, i));
    return ranges;
}

std::int32_t ReferenceHash(const Ranges& ranges) {
    std::vector<std::int32_t> list;
    for (const auto& [start, end] : ranges) {
        list.push_back(start);
        list.push_back(end + 1);
    }
    if (list.empty() || list.back() != High) list.push_back(High);
    auto result = static_cast<std::uint32_t>(list.size());
    for (const auto value : list) result = result * 1000003u + static_cast<std::uint32_t>(value);
    return static_cast<std::int32_t>(result);
}

std::int32_t ReferenceFind(const Ranges& ranges, std::int32_t codePoint) {
    std::vector<std::int32_t> list;
    for (const auto& [start, end] : ranges) {
        list.push_back(start);
        list.push_back(end + 1);
    }
    if (list.empty() || list.back() != High) list.push_back(High);
    for (std::size_t i = 0; i < list.size(); ++i)
        if (codePoint < list[i]) return static_cast<std::int32_t>(i);
    return static_cast<std::int32_t>(list.size()) - 1;
}

void CheckAgainstModel(void* set, const std::vector<bool>& model, std::mt19937& random) {
    Ranges expected;
    std::int32_t size = 0;
    for (std::int32_t c = 0; c < High; ++c) {
        if (!model[static_cast<std::size_t>(c)]) continue;
        ++size;
        if (!expected.empty() && expected.back().second == c - 1) expected.back().second = c;
        else expected.emplace_back(c, c);
    }
    Expect(RangesOf(set) == expected, "ranges match the code point model");
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set), size, "size");
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(set), size == 0, "isEmpty");
    ExpectInt(_ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix(set), ReferenceHash(expected), "hashCode");
    std::uniform_int_distribution<std::int32_t> any(-2, High + 2);
    for (int probe = 0; probe < 4000; ++probe) {
        const auto c = any(random);
        const bool in = c >= 0 && c < High && model[static_cast<std::size_t>(c)];
        ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, c), in, "contains");
        ExpectInt(_ZNK6icu_6810UnicodeSet13findCodePointEi_nid_postfix(set, c), ReferenceFind(expected, c), "findCodePoint");
        if (c >= 0 && c < High) {
            std::int32_t index = 0;
            for (const auto& [start, end] : expected) {
                if (c > end) index += end - start + 1;
                else if (c >= start) index += c - start;
            }
            ExpectInt(_ZNK6icu_6810UnicodeSet7indexOfEi_nid_postfix(set, c), in ? index : -1, "indexOf");
            if (in) ExpectInt(_ZNK6icu_6810UnicodeSet6charAtEi_nid_postfix(set, index), c, "charAt");
        }
    }
    ExpectInt(_ZNK6icu_6810UnicodeSet6charAtEi_nid_postfix(set, size), -1, "charAt past the end");
}

void ModelOperations() {
    std::mt19937 random(0x5e7);
    std::vector<bool> model(High, false);
    SetMemory memory;
    void* set = memory.get();
    _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(set);
    Expect(memory.CanaryIntact(), "constructor stays inside 200 bytes");
    CheckAgainstModel(set, model, random);
    std::uniform_int_distribution<std::int32_t> point(0, High - 1);
    std::uniform_int_distribution<int> operation(0, 8);
    for (int round = 0; round < 60; ++round) {
        auto start = point(random);
        auto end = std::min(High - 1, start + static_cast<std::int32_t>(random() % 5000));
        if (round % 7 == 0) std::swap(start, end);
        const int op = operation(random);
        void* returned = nullptr;
        for (std::int32_t c = 0; c < High; ++c) {
            const bool inRange = start <= end && c >= start && c <= end;
            auto bit = model[static_cast<std::size_t>(c)];
            if (op == 0 && inRange) bit = true;
            if (op == 1 && inRange) bit = false;
            if (op == 2 && !inRange) bit = false;
            if (op == 3 && inRange) bit = !bit;
            if (op == 4) bit = !bit;
            if (op == 5) bit = inRange;
            if (op == 6 && c == start) bit = true;
            if (op == 7 && c == start) bit = false;
            if (op == 8 && c == start) bit = !bit;
            model[static_cast<std::size_t>(c)] = bit;
        }
        if (op == 0) returned = _ZN6icu_6810UnicodeSet3addEii_nid_postfix(set, start, end);
        if (op == 1) returned = _ZN6icu_6810UnicodeSet6removeEii_nid_postfix(set, start, end);
        if (op == 2) returned = _ZN6icu_6810UnicodeSet6retainEii_nid_postfix(set, start, end);
        if (op == 3) returned = _ZN6icu_6810UnicodeSet10complementEii_nid_postfix(set, start, end);
        if (op == 4) returned = _ZN6icu_6810UnicodeSet10complementEv_nid_postfix(set);
        if (op == 5) returned = _ZN6icu_6810UnicodeSet3setEii_nid_postfix(set, start, end);
        if (op == 6) returned = _ZN6icu_6810UnicodeSet3addEi_nid_postfix(set, start);
        if (op == 7) returned = _ZN6icu_6810UnicodeSet6removeEi_nid_postfix(set, start);
        if (op == 8) returned = _ZN6icu_6810UnicodeSet10complementEi_nid_postfix(set, start);
        Expect(returned == set, "mutators return this");
        if (round % 6 == 5) CheckAgainstModel(set, model, random);
    }
    CheckAgainstModel(set, model, random);
    std::vector<bool> retained(High, false);
    retained[0x41] = true;
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(set, 0x41);
    _ZN6icu_6810UnicodeSet6retainEi_nid_postfix(set, 0x41);
    CheckAgainstModel(set, retained, random);
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set);
    Expect(memory.CanaryIntact(), "destructor stays inside 200 bytes");
}

void Layout() {
    SetMemory memory;
    void* set = memory.get();
    _ZN6icu_6810UnicodeSetC2Eii_nid_postfix(set, 0x61, 0x63);
    Expect(Vtable(set) != nullptr && Vtable(set, 8) != nullptr, "both virtual table pointers are written");
    ExpectInt(memory.Flags(), 0, "fFlags of a new set");
    Expect(!memory.Frozen(), "a new set is not frozen");
    Expect(memory.CanaryIntact(), "constructor stays inside 200 bytes");
    ExpectInt(reinterpret_cast<const std::ptrdiff_t*>(Vtable(set))[-2], 0, "primary offset to top");
    ExpectInt(reinterpret_cast<const std::ptrdiff_t*>(Vtable(set, 8))[-2], -8, "matcher offset to top");

    using Contains = std::int8_t (APS5_VABI*)(const void*, std::int32_t);
    using Clone = void* (APS5_VABI*)(const void*);
    using Destroy = void (APS5_VABI*)(void*);
    using IndexValue = std::int8_t (APS5_VABI*)(const void*, std::uint8_t);
    using AddTo = void (APS5_VABI*)(const void*, void*);
    using ClassId = const void* (APS5_VABI*)(const void*);
    using ToMatcher = void* (APS5_VABI*)(const void*);
    Expect(SlotAt<ClassId>(set, 2)(set) == _ZN6icu_6810UnicodeSet16getStaticClassIDEv_nid_postfix(), "virtual getDynamicClassID");
    Expect(SlotAt<Contains>(set, 7)(set, 0x62) == 1 && SlotAt<Contains>(set, 7)(set, 0x64) == 0, "virtual contains");
    Expect(SlotAt<ToMatcher>(set, 4)(set) == memory.bytes + 8, "virtual toMatcher");
    Expect(SlotAt<ToMatcher>(set, 5)(set) == nullptr, "virtual toReplacer");
    ExpectInt(SlotAt<std::int32_t (APS5_VABI*)(const void*)>(set, 12)(set), 3, "virtual size");
    void* copy = SlotAt<Clone>(set, 3)(set);
    Expect(copy != nullptr && _ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(set, copy) == 1, "virtual clone");
    const void* matcher = memory.bytes + 8;
    Expect(SlotAt<IndexValue>(matcher, 4)(matcher, 0x63) == 1 && SlotAt<IndexValue>(matcher, 4)(matcher, 0x64) == 0,
           "matchesIndexValue through the matcher table");
    SetMemory target;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(target.get(), 0x30, 0x30);
    SlotAt<AddTo>(matcher, 5)(matcher, target.get());
    Expect(RangesOf(target.get()) == Ranges{{0x30, 0x30}, {0x61, 0x63}}, "addMatchSetTo through the matcher table");
    _ZThn8_NK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(matcher, target.get());
    _ZNK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(set, target.get());
    Expect(RangesOf(target.get()) == Ranges{{0x30, 0x30}, {0x61, 0x63}}, "addMatchSetTo is idempotent");
    SlotAt<Destroy>(static_cast<unsigned char*>(copy) + 8, 1)(static_cast<unsigned char*>(copy) + 8);
    void* second = _ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix(set);
    SlotAt<Destroy>(second, 1)(second);
    _ZThn8_N6icu_6810UnicodeSetD1Ev_nid_postfix(target.bytes + 8);
    Expect(Vtable(target.get()) == nullptr, "destroyed through the matcher thunk");
    _ZN6icu_6810UnicodeSetD2Ev_nid_postfix(set);
    Expect(Rejects([set] { _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set); }), "a destroyed set is rejected");
    Expect(Rejects([set] { _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set); }), "a second destruction is rejected");
    Expect(Rejects([] { _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(nullptr); }), "a null set is rejected");
}

void Strings() {
    SetMemory memory;
    void* set = memory.get();
    _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(set);
    const StringMemory ab(u"ab"), empty(u""), a(u"a"), emoji(u"\U0001F600"), lone(u"\xd83d"), pair(u"\xd83d" u"x");
    const StringMemory longText(u"abcdefghijklmnopqrstuvwxyz0123456789");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(a.get()), 0x61, "getSingleCP of one unit");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(emoji.get()), 0x1f600, "getSingleCP of a pair");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(lone.get()), 0xd83d, "getSingleCP of a lone lead");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(pair.get()), -1, "getSingleCP of a broken pair");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(ab.get()), -1, "getSingleCP of two units");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(empty.get()), -1, "getSingleCP of empty");
    ExpectInt(_ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(longText.get()), -1, "getSingleCP of a heap string");

    Expect(_ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, empty.get()) == set, "add returns this");
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set), 0, "the empty string is not added");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(set, empty.get()), 0, "contains empty");
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, ab.get());
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, emoji.get());
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, longText.get());
    Expect(RangesOf(set) == Ranges{{0x1f600, 0x1f600}}, "a single code point string adds the code point");
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set), 3, "size counts strings");
    ExpectInt(_ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(set), 1, "hasStrings");
    ExpectInt(_ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(set), 2, "stringsSize");
    ExpectInt(_ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(set, ab.get()), 1, "stringsContains");
    ExpectInt(_ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(set, emoji.get()), 0, "stringsContains code point");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(set, ab.get()), 1, "contains string");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(set, emoji.get()), 1, "contains code point string");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(set, a.get()), 0, "does not contain a");
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(set), 0, "not empty");
    ExpectInt(_ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(set, 0x61), 1, "matchesIndexValue from a string");
    ExpectInt(_ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(set, 0x62), 0, "matchesIndexValue misses");

    _ZN6icu_6810UnicodeSet10complementERKNS_13UnicodeStringE_nid_postfix(set, ab.get());
    _ZN6icu_6810UnicodeSet10complementERKNS_13UnicodeStringE_nid_postfix(set, empty.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(set), 1, "complement removes a present string");
    _ZN6icu_6810UnicodeSet10complementERKNS_13UnicodeStringE_nid_postfix(set, ab.get());
    _ZN6icu_6810UnicodeSet6removeERKNS_13UnicodeStringE_nid_postfix(set, longText.get());
    _ZN6icu_6810UnicodeSet6removeERKNS_13UnicodeStringE_nid_postfix(set, emoji.get());
    _ZN6icu_6810UnicodeSet6removeERKNS_13UnicodeStringE_nid_postfix(set, empty.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set), 1, "remove strings and code points");

    const StringMemory abc(u"abcb"), bd(u"bd");
    _ZN6icu_6810UnicodeSet6addAllERKNS_13UnicodeStringE_nid_postfix(set, abc.get());
    Expect(RangesOf(set) == Ranges{{0x61, 0x63}}, "addAll of a string");
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(set, abc.get()), 1, "containsAll string");
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(set, bd.get()), 0, "containsAll misses");
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(set, ab.get()), 1, "containsAll spans a string");
    ExpectInt(_ZNK6icu_6810UnicodeSet12containsNoneERKNS_13UnicodeStringE_nid_postfix(set, emoji.get()), 1, "containsNone string");
    ExpectInt(_ZNK6icu_6810UnicodeSet12containsNoneERKNS_13UnicodeStringE_nid_postfix(set, bd.get()), 0, "containsNone hits");
    _ZN6icu_6810UnicodeSet13complementAllERKNS_13UnicodeStringE_nid_postfix(set, bd.get());
    Expect(RangesOf(set) == Ranges{{0x61, 0x61}, {0x63, 0x64}}, "complementAll of a string");
    _ZN6icu_6810UnicodeSet9retainAllERKNS_13UnicodeStringE_nid_postfix(set, bd.get());
    Expect(RangesOf(set) == Ranges{{0x64, 0x64}}, "retainAll of a string");
    _ZN6icu_6810UnicodeSet9removeAllERKNS_13UnicodeStringE_nid_postfix(set, bd.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(set), 0, "removeAll of a string");
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, ab.get());
    _ZN6icu_6810UnicodeSet16removeAllStringsEv_nid_postfix(set);
    ExpectInt(_ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(set), 0, "removeAllStrings");

    void* fromString = _ZN6icu_6810UnicodeSet10createFromERKNS_13UnicodeStringE_nid_postfix(ab.get());
    void* fromEmpty = _ZN6icu_6810UnicodeSet10createFromERKNS_13UnicodeStringE_nid_postfix(empty.get());
    void* fromAll = _ZN6icu_6810UnicodeSet13createFromAllERKNS_13UnicodeStringE_nid_postfix(abc.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(fromString), 1, "createFrom");
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(fromEmpty), 1, "createFrom empty");
    Expect(RangesOf(fromAll) == Ranges{{0x61, 0x63}}, "createFromAll");
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(fromString);
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(fromEmpty);
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(fromAll);

    unsigned char broken[64]{};
    const auto brokenFlags = static_cast<std::int16_t>((30 << 5) | 2);
    std::memcpy(broken + 8, &brokenFlags, sizeof(brokenFlags));
    Expect(Rejects([set, &broken] { _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, broken); }),
           "an inline string longer than its buffer is rejected");
    Expect(Rejects([set] { _ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(set, nullptr); }), "a null string is rejected");
    unsigned char bogus[64]{};
    bogus[8] = 1;
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(set, bogus), 1, "a bogus string is empty");

    const StringMemory bracket(u"x[a]"), posix(u"[:Lu:]"), perl(u"\\p{L}"), upper(u"\\P{L}"), name(u"\\N{x}"), plain(u"abcde");
    using Resembles = std::int8_t (APS5_VABI*)(const void*, std::int32_t);
    const Resembles pattern = &_ZN6icu_6810UnicodeSet16resemblesPatternERKNS_13UnicodeStringEi_nid_postfix;
    const Resembles property = &_ZN6icu_6810UnicodeSet24resemblesPropertyPatternERKNS_13UnicodeStringEi_nid_postfix;
    ExpectInt(pattern(bracket.get(), 1), 1, "resemblesPattern [");
    ExpectInt(pattern(bracket.get(), 3), 0, "resemblesPattern needs one more unit");
    ExpectInt(pattern(bracket.get(), 0), 0, "resemblesPattern x");
    ExpectInt(property(posix.get(), 0), 1, "resemblesPropertyPattern [:");
    ExpectInt(property(perl.get(), 0), 1, "resemblesPropertyPattern \\p");
    ExpectInt(property(upper.get(), 0), 1, "resemblesPropertyPattern \\P");
    ExpectInt(property(name.get(), 0), 1, "resemblesPropertyPattern \\N");
    ExpectInt(property(plain.get(), 0), 0, "resemblesPropertyPattern plain");
    ExpectInt(property(posix.get(), 2), 0, "resemblesPropertyPattern too short");
    ExpectInt(pattern(posix.get(), 0), 1, "resemblesPattern property");
    ExpectInt(pattern(plain.get(), 0x7ffffffe), 0, "resemblesPattern far position");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set);
}

void CopiesAndFreezing() {
    SetMemory source, frozenCopy, thawed, assigned, other;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(source.get(), 0x41, 0x5a);
    const StringMemory xy(u"xy");
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(source.get(), xy.get());
    Expect(_ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(source.get()) == source.get(), "freeze returns this");
    Expect(source.Frozen(), "freeze is visible to the inline isFrozen");
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(source.get(), 0x30);
    _ZN6icu_6810UnicodeSet5clearEv_nid_postfix(source.get());
    _ZN6icu_6810UnicodeSet7compactEv_nid_postfix(source.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(source.get()), 27, "a frozen set does not change");

    _ZN6icu_6810UnicodeSetC1ERKS0__nid_postfix(frozenCopy.get(), source.get());
    Expect(frozenCopy.Frozen(), "the copy constructor keeps a frozen set frozen");
    _ZN6icu_6810UnicodeSetC2ERKS0_a_nid_postfix(thawed.get(), source.get(), 1);
    Expect(!thawed.Frozen(), "the thawing copy constructor thaws");
    ExpectInt(_ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(thawed.get(), source.get()), 1, "thawed copy equals");
    ExpectInt(_ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix(thawed.get()), _ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix(source.get()), "hash");
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(thawed.get(), 0x30);
    ExpectInt(_ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(thawed.get(), source.get()), 0, "changed copy differs");

    void* clone = _ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix(source.get());
    void* thawedClone = _ZNK6icu_6810UnicodeSet13cloneAsThawedEv_nid_postfix(source.get());
    std::uint64_t bmp = 0;
    std::memcpy(&bmp, static_cast<unsigned char*>(clone) + 40, sizeof(bmp));
    Expect(bmp != 0, "clone of a frozen set is frozen");
    std::memcpy(&bmp, static_cast<unsigned char*>(thawedClone) + 40, sizeof(bmp));
    ExpectInt(static_cast<std::int64_t>(bmp), 0, "cloneAsThawed is not frozen");
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(clone);
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(thawedClone);

    _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(assigned.get());
    Expect(_ZN6icu_6810UnicodeSetaSERKS0__nid_postfix(assigned.get(), source.get()) == assigned.get(), "operator= returns this");
    Expect(assigned.Frozen(), "operator= copies the frozen state");
    _ZN6icu_6810UnicodeSetaSERKS0__nid_postfix(assigned.get(), thawed.get());
    ExpectInt(_ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(assigned.get(), source.get()), 1, "operator= into a frozen set does nothing");
    _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(other.get());
    _ZN6icu_6810UnicodeSet8copyFromERKS0_a_nid_postfix(other.get(), source.get(), 1);
    Expect(!other.Frozen(), "copyFrom as thawed");
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKS0__nid_postfix(other.get(), source.get()), 1, "copyFrom copies");
    ExpectInt(_ZNK6icu_6810UnicodeSet11containsAllERKS0__nid_postfix(source.get(), thawed.get()), 0, "containsAll misses");
    ExpectInt(_ZNK6icu_6810UnicodeSet12containsNoneERKS0__nid_postfix(source.get(), thawed.get()), 0, "containsNone hits");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEii_nid_postfix(source.get(), 0x41, 0x5a), 1, "contains range");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEii_nid_postfix(source.get(), 0x40, 0x5a), 0, "contains range misses");
    ExpectInt(_ZNK6icu_6810UnicodeSet12containsNoneEii_nid_postfix(source.get(), 0x5b, 0x60), 1, "containsNone range");

    _ZN6icu_6810UnicodeSet10setToBogusEv_nid_postfix(other.get());
    ExpectInt(other.Flags(), 1, "setToBogus is visible to the inline isBogus");
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(other.get()), 1, "a bogus set is empty");
    _ZN6icu_6810UnicodeSet8copyFromERKS0_a_nid_postfix(thawed.get(), other.get(), 1);
    ExpectInt(thawed.Flags(), 1, "copyFrom of a bogus set");
    _ZN6icu_6810UnicodeSet5clearEv_nid_postfix(other.get());
    ExpectInt(other.Flags(), 0, "clear resets bogus");

    _ZN6icu_6810UnicodeSet9retainAllERKS0__nid_postfix(other.get(), source.get());
    _ZN6icu_6810UnicodeSet6addAllERKS0__nid_postfix(other.get(), source.get());
    _ZN6icu_6810UnicodeSet9removeAllERKS0__nid_postfix(other.get(), frozenCopy.get());
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(other.get()), 1, "addAll then removeAll");
    _ZN6icu_6810UnicodeSet3addEii_nid_postfix(other.get(), 0x30, 0x41);
    _ZN6icu_6810UnicodeSet13complementAllERKS0__nid_postfix(other.get(), source.get());
    Expect(RangesOf(other.get()) == Ranges{{0x30, 0x40}, {0x42, 0x5a}}, "complementAll of a set");
    ExpectInt(_ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(other.get()), 1, "complementAll adds strings");
    _ZN6icu_6810UnicodeSet9retainAllERKS0__nid_postfix(other.get(), source.get());
    Expect(RangesOf(other.get()) == Ranges{{0x42, 0x5a}}, "retainAll of a set");

    for (auto* memory : {&source, &frozenCopy, &thawed, &assigned, &other}) _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(memory->get());
}

void Serialization() {
    SetMemory set, empty, restored, bad;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(set.get(), 0x41, 0x43);
    _ZN6icu_6810UnicodeSet3addEii_nid_postfix(set.get(), 0x10000, 0x10001);
    std::array<std::uint16_t, 12> buffer{};
    buffer.fill(0xeeee);
    std::int32_t error = Success;
    ExpectInt(_ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(set.get(), buffer.data(), 3, &error), 8, "serialize length");
    ExpectInt(error, BufferOverflow, "serialize overflow");
    Expect(buffer[0] == 0xeeee, "overflow writes nothing");
    error = Success;
    ExpectInt(_ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(set.get(), buffer.data(), 12, &error), 8, "serialize");
    ExpectInt(error, Success, "serialize status");
    const std::array<std::uint16_t, 9> expected{0x8006, 2, 0x41, 0x44, 1, 0, 1, 2, 0xeeee};
    Expect(std::equal(expected.begin(), expected.end(), buffer.begin()), "serialized form");
    _ZN6icu_6810UnicodeSetC1EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(restored.get(), buffer.data(), 8, 0, &error);
    ExpectInt(error, Success, "deserialize status");
    ExpectInt(_ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(restored.get(), set.get()), 1, "round trip");

    _ZN6icu_6810UnicodeSetC2Ev_nid_postfix(empty.get());
    buffer.fill(0xeeee);
    ExpectInt(_ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(empty.get(), buffer.data(), 1, &error), 1, "serialize empty");
    ExpectInt(buffer[0], 0, "empty serialized form");
    ExpectInt(_ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(empty.get(), nullptr, 1, &error), 0, "null destination");
    ExpectInt(error, IllegalArgument, "null destination with capacity");
    ExpectInt(_ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(empty.get(), buffer.data(), 1, &error), 0, "failing status");
    ExpectInt(error, IllegalArgument, "failing status is kept");

    error = Success;
    _ZN6icu_6810UnicodeSetC2EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(bad.get(), buffer.data(), 1, 1, &error);
    ExpectInt(error, IllegalArgument, "unknown serialization");
    ExpectInt(bad.Flags(), 1, "unknown serialization is bogus");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(bad.get());
    error = IllegalArgument;
    _ZN6icu_6810UnicodeSetC2EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(bad.get(), nullptr, 0, 0, &error);
    ExpectInt(error, IllegalArgument, "failing status is kept by the constructor");
    ExpectInt(bad.Flags(), 1, "failing status makes a bogus set");
    for (auto* memory : {&set, &empty, &restored, &bad}) _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(memory->get());
}

struct alignas(8) IteratorMemory {
    unsigned char bytes[IteratorSize + 8];

    IteratorMemory() {
        std::memset(bytes, 0x5a, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    std::int32_t Field(std::size_t offset) const {
        std::int32_t value = 0;
        std::memcpy(&value, bytes + offset, sizeof(value));
        return value;
    }
};

std::vector<std::pair<std::int32_t, std::int32_t>> Walk(void* iterator, bool ranges) {
    std::vector<std::pair<std::int32_t, std::int32_t>> items;
    auto* memory = static_cast<IteratorMemory*>(iterator);
    while (ranges ? _ZN6icu_6818UnicodeSetIterator9nextRangeEv_nid_postfix(iterator) : _ZN6icu_6818UnicodeSetIterator4nextEv_nid_postfix(iterator))
        items.emplace_back(memory->Field(8), memory->Field(8) == -1 ? -1 : memory->Field(12));
    return items;
}

int loadRangeCalls = 0;
int liveAllocations = 0;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI HostReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI HostRelease(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

void APS5_VABI CountingLoadRange(void* iterator, std::int32_t range) {
    ++loadRangeCalls;
    _ZN6icu_6818UnicodeSetIterator9loadRangeEi_nid_postfix(iterator, range);
}

void Iteration() {
    SetMemory set;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(set.get(), 0x61, 0x63);
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(set.get(), 0x1f600);
    const StringMemory xy(u"xy");
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set.get(), xy.get());

    IteratorMemory iterator;
    _ZN6icu_6818UnicodeSetIteratorC1ERKNS_10UnicodeSetE_nid_postfix(iterator.get(), set.get());
    Expect(iterator.bytes[IteratorSize] == 0x5a, "iterator constructor stays inside 64 bytes");
    using Items = std::vector<std::pair<std::int32_t, std::int32_t>>;
    Expect(Walk(&iterator, false) == Items{{0x61, 0x61}, {0x62, 0x62}, {0x63, 0x63}, {0x1f600, 0x1f600}, {-1, -1}}, "next");
    Expect(!_ZN6icu_6818UnicodeSetIterator4nextEv_nid_postfix(iterator.get()), "next stays at the end");
    _ZN6icu_6818UnicodeSetIterator5resetEv_nid_postfix(iterator.get());
    Expect(Walk(&iterator, true) == Items{{0x61, 0x63}, {0x1f600, 0x1f600}, {-1, -1}}, "nextRange");
    std::uint64_t string = 1;
    std::memcpy(&string, iterator.bytes + 16, sizeof(string));
    ExpectInt(static_cast<std::int64_t>(string), 0, "nextRange clears the string at the end");

    using ClassId = const void* (APS5_VABI*)(const void*);
    const auto* id = _ZN6icu_6818UnicodeSetIterator16getStaticClassIDEv_nid_postfix();
    Expect(id != nullptr && id != _ZN6icu_6810UnicodeSet16getStaticClassIDEv_nid_postfix(), "iterator class id");
    Expect(_ZNK6icu_6818UnicodeSetIterator17getDynamicClassIDEv_nid_postfix(iterator.get()) == id, "iterator dynamic class id");
    Expect(SlotAt<ClassId>(iterator.get(), 2)(iterator.get()) == id, "iterator virtual class id");

    std::array<Slot, 6> table{};
    std::memcpy(table.data(), reinterpret_cast<const Slot*>(Vtable(iterator.get())) - 2, 6 * sizeof(Slot));
    table[5] = reinterpret_cast<Slot>(&CountingLoadRange);
    const Slot* derived = table.data() + 2;
    std::memcpy(iterator.bytes, &derived, sizeof(derived));
    loadRangeCalls = 0;
    _ZN6icu_6818UnicodeSetIterator5resetEv_nid_postfix(iterator.get());
    Expect(Walk(&iterator, true).size() == 3, "iteration through an overriding loadRange");
    ExpectInt(loadRangeCalls, 2, "loadRange is called through the virtual table");

    SetMemory other;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(other.get(), 0x30, 0x31);
    _ZN6icu_6818UnicodeSetIterator5resetERKNS_10UnicodeSetE_nid_postfix(iterator.get(), other.get());
    Expect(Walk(&iterator, false) == Items{{0x30, 0x30}, {0x31, 0x31}}, "reset to another set");
    _ZN6icu_6818UnicodeSetIteratorD1Ev_nid_postfix(iterator.get());

    IteratorMemory empty;
    _ZN6icu_6818UnicodeSetIteratorC2Ev_nid_postfix(empty.get());
    ExpectInt(empty.Field(32), -1, "endRange of an iterator without a set");
    Expect(!_ZN6icu_6818UnicodeSetIterator4nextEv_nid_postfix(empty.get()), "an iterator without a set is empty");
    Expect(!_ZN6icu_6818UnicodeSetIterator9nextRangeEv_nid_postfix(empty.get()), "an iterator without a set has no range");
    _ZN6icu_6818UnicodeSetIteratorD2Ev_nid_postfix(empty.get());

    void* heap = uprv_malloc_nid_postfix(IteratorSize);
    _ZN6icu_6818UnicodeSetIteratorC2ERKNS_10UnicodeSetE_nid_postfix(heap, set.get());
    using Destroy = void (APS5_VABI*)(void*);
    SlotAt<Destroy>(heap, 1)(heap);
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set.get());
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(other.get());
}

void BaseClasses() {
    alignas(8) unsigned char object[32];
    std::memset(object, 0x11, sizeof(object));
    unsigned char before[32];
    std::memcpy(before, object, sizeof(object));
    Expect(_ZNK6icu_6814UnicodeFunctor9toMatcherEv_nid_postfix(object) == nullptr, "UnicodeFunctor::toMatcher");
    Expect(_ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix(object) == nullptr, "UnicodeFunctor::toReplacer");
    Expect(_ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(object) == object + 8, "UnicodeFilter::toMatcher");
    _ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix(object, object);
    _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(object);
    _ZN6icu_6813UnicodeFilterD2Ev_nid_postfix(object);
    _ZThn8_N6icu_6813UnicodeFilterD1Ev_nid_postfix(object + 8);
    _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(object);
    _ZN6icu_6814UnicodeFunctorD2Ev_nid_postfix(object);
    _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(object + 8);
    _ZN6icu_6814UnicodeMatcherD2Ev_nid_postfix(object + 8);
    Expect(std::memcmp(before, object, sizeof(object)) == 0, "base destructors and setData leave the object alone");
    _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix(uprv_malloc_nid_postfix(16));
    _ZThn8_N6icu_6813UnicodeFilterD0Ev_nid_postfix(static_cast<unsigned char*>(uprv_malloc_nid_postfix(16)) + 8);
    _ZN6icu_6814UnicodeFunctorD0Ev_nid_postfix(uprv_malloc_nid_postfix(16));

    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(0), 25, "nextCapacity 0");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(24), 49, "nextCapacity 24");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(25), 125, "nextCapacity 25");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(2500), 12500, "nextCapacity 2500");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(2501), 5002, "nextCapacity 2501");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(600000), 0x110001, "nextCapacity limit");
    ExpectInt(_ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(0x40000001), -2147483646, "nextCapacity wraps like the console");
}

void SetsFromTheCInterface() {
    USet* open = uset_openEmpty_nid_postfix();
    _ZN6icu_6810UnicodeSet3addEii_nid_postfix(open, 0x41, 0x42);
    ExpectInt(uset_contains_nid_postfix(open, 0x42), 1, "C++ add on a uset_openEmpty set");
    SetMemory object;
    _ZN6icu_6810UnicodeSetC1ERKS0__nid_postfix(object.get(), open);
    ExpectInt(uset_contains_nid_postfix(reinterpret_cast<const USet*>(object.get()), 0x41), 1, "uset_contains on a constructed set");
    ExpectInt(uset_getItemCount_nid_postfix(reinterpret_cast<const USet*>(object.get())), 1, "uset_getItemCount on a constructed set");
    std::int32_t error = Success;
    const USet* space = u_getBinaryPropertySet_nid_postfix(WhiteSpace, &error);
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(space, 0x20), 1, "contains on a property set");
    const auto spaceSize = _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(space);
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(const_cast<USet*>(space), 0x41);
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(space), spaceSize, "a property set is frozen");
    _ZN6icu_6810UnicodeSet6addAllERKS0__nid_postfix(object.get(), space);
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(object.get()), spaceSize + 2, "addAll of a property set");
    auto* constructed = reinterpret_cast<USet*>(object.get());
    USet* digits = uset_openEmpty_nid_postfix();
    uset_add_nid_postfix(digits, 0x30);
    uset_add_nid_postfix(constructed, 0x2603);
    uset_addRange_nid_postfix(constructed, 0x2600, 0x2602);
    uset_addAll_nid_postfix(constructed, digits);
    uset_close_nid_postfix(digits);
    ExpectInt(uset_contains_nid_postfix(constructed, 0x2603), 1, "uset_add on a constructed set");
    ExpectInt(uset_contains_nid_postfix(constructed, 0x2601), 1, "uset_addRange on a constructed set");
    ExpectInt(uset_contains_nid_postfix(constructed, 0x30), 1, "uset_addAll on a constructed set");
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(object.get()), spaceSize + 7, "uset_* additions reach the C++ set");
    uset_close_nid_postfix(static_cast<USet*>(_ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix(object.get())));
    Expect(Rejects([open] { _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(open); }), "the complete destructor rejects a set from uset_openEmpty");
    uset_close_nid_postfix(open);
    USet* deleted = uset_openEmpty_nid_postfix();
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(deleted, 0x41);
    _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(deleted);
    Expect(Rejects([space] { _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(const_cast<USet*>(space)); }), "deleting a property set is rejected");
    ExpectInt(uset_contains_nid_postfix(space, 0x20), 1, "a rejected deletion leaves the property set");
    Expect(Rejects([] {
               alignas(8) unsigned char junk[64]{};
               _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(junk);
           }),
           "memory that is not a set is rejected");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(object.get());
}

struct alignas(8) TextObject {
    const Slot* vtable;
    const std::u16string* text;
};

char16_t APS5_VABI TextCharAt(const void* self, std::int32_t offset) {
    const auto& text = *static_cast<const TextObject*>(self)->text;
    return offset >= 0 && offset < static_cast<std::int32_t>(text.size()) ? text[static_cast<std::size_t>(offset)] : u'\xffff';
}

std::int32_t APS5_VABI TextChar32At(const void* self, std::int32_t offset) {
    const auto& text = *static_cast<const TextObject*>(self)->text;
    const auto size = static_cast<std::int32_t>(text.size());
    if (offset < 0 || offset >= size) return 0xffff;
    const auto at = [&text](std::int32_t index) { return static_cast<std::int32_t>(text[static_cast<std::size_t>(index)]); };
    const auto pair = [](std::int32_t lead, std::int32_t trail) { return 0x10000 + ((lead - 0xd800) << 10) + (trail - 0xdc00); };
    const auto c = at(offset);
    if (c >= 0xd800 && c < 0xdc00 && offset + 1 < size && at(offset + 1) >= 0xdc00 && at(offset + 1) < 0xe000) return pair(c, at(offset + 1));
    if (c >= 0xdc00 && c < 0xe000 && offset > 0 && at(offset - 1) >= 0xd800 && at(offset - 1) < 0xdc00) return pair(at(offset - 1), c);
    return c;
}

std::int8_t APS5_VABI ContainsQ(const void*, std::int32_t c) {
    return c == u'q';
}

using Matches = std::int32_t (APS5_VABI*)(void*, const void*, std::int32_t*, std::int32_t, std::int8_t);

void Matching() {
    std::array<Slot, 11> textTable{};
    textTable[9] = reinterpret_cast<Slot>(&TextCharAt);
    textTable[10] = reinterpret_cast<Slot>(&TextChar32At);
    const std::u16string content = u"cabq\U0001F600z";
    const TextObject text{textTable.data(), &content};
    SetMemory memory;
    void* set = memory.get();
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(set, 0x61, 0x62);
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(set, 0x1f600);
    const StringMemory ca(u"ca"), cab(u"cab"), cz(u"cz");
    for (const auto* string : {&cz, &cab, &ca}) _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, string->get());
    const auto run = [&text](Matches call, void* self, std::int32_t start, std::int32_t limit, bool incremental, std::int32_t expected,
                             std::int32_t end, const char* what) {
        std::int32_t offset = start;
        ExpectInt(call(self, &text, &offset, limit, incremental), expected, what);
        ExpectInt(offset, end, what);
    };
    const Matches matches = &_ZN6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix;
    run(matches, set, 0, 7, false, 2, 3, "the longest string matches");
    run(matches, set, 0, 2, true, 1, 0, "a string reaching the limit is a partial match");
    run(matches, set, 1, 7, false, 2, 2, "a code point matches after the strings");
    run(matches, set, 4, 7, false, 2, 6, "a supplementary code point matches");
    run(matches, set, 6, 0, false, 0, 6, "backward mismatch");
    run(matches, set, 5, 0, false, 2, 3, "backward over a surrogate pair");
    run(matches, set, 2, 0, false, 2, 1, "backward code point after a shorter string match");
    run(matches, set, 2, 0, true, 1, 2, "backward partial string match");
    run(matches, set, 3, 3, true, 0, 3, "an empty range without U+FFFF");
    _ZN6icu_6810UnicodeSet3addEi_nid_postfix(set, 0xffff);
    run(matches, set, 3, 3, true, 1, 3, "an empty range with U+FFFF, incremental");
    run(matches, set, 3, 3, false, 2, 3, "an empty range with U+FFFF");
    void* matcher = memory.bytes + 8;
    run(SlotAt<Matches>(set, 8), set, 0, 7, false, 2, 3, "matches through the primary table");
    run(SlotAt<Matches>(matcher, 2, 0), matcher, 0, 7, false, 2, 3, "matches through the matcher table");
    run(&_ZThn8_N6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix, matcher, 1, 7, false, 2, 2, "the matches thunk");

    using MatchRest = std::int32_t (APS5_VABI*)(const void*, std::int32_t, std::int32_t, const void*);
    const MatchRest rest = &_ZN6icu_6810UnicodeSet9matchRestERKNS_11ReplaceableEiiRKNS_13UnicodeStringE_nid_postfix;
    ExpectInt(rest(&text, 0, 7, cab.get()), 3, "matchRest");
    ExpectInt(rest(&text, 0, 2, cab.get()), 2, "matchRest up to the limit");
    ExpectInt(rest(&text, 0, 7, cz.get()), 0, "matchRest mismatch");
    ExpectInt(rest(&text, 2, 0, cab.get()), 2, "matchRest backward");

    std::array<Slot, 8> filterTable{};
    filterTable[7] = reinterpret_cast<Slot>(&ContainsQ);
    alignas(8) unsigned char filter[16]{};
    const Slot* filterVtable = filterTable.data();
    std::memcpy(filter, &filterVtable, sizeof(filterVtable));
    const Matches filterMatches = &_ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix;
    run(filterMatches, filter, 3, 7, false, 2, 4, "UnicodeFilter::matches calls the virtual contains");
    run(filterMatches, filter, 0, 7, false, 0, 0, "UnicodeFilter::matches mismatch");
    run(filterMatches, filter, 3, 0, false, 2, 2, "UnicodeFilter::matches backward");
    run(filterMatches, filter, 7, 7, true, 1, 7, "UnicodeFilter::matches at the limit");
    run(&_ZThn8_N6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix, filter + 8, 3, 7, false, 2, 4, "the filter matches thunk");
    run(filterMatches, set, 0, 7, false, 0, 0, "UnicodeFilter::matches on a set ignores its strings");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set);
}

void ListOperations() {
    using ListOperation = void (APS5_VABI*)(void*, const std::int32_t*, std::int32_t, std::int8_t);
    const ListOperation add = &_ZN6icu_6810UnicodeSet3addEPKiia_nid_postfix;
    const ListOperation retain = &_ZN6icu_6810UnicodeSet6retainEPKiia_nid_postfix;
    const ListOperation exclusiveOr = &_ZN6icu_6810UnicodeSet11exclusiveOrEPKiia_nid_postfix;
    const std::int32_t y[] = {0x62, 0x66, High};
    const std::int32_t z[] = {0, 0x62, High};
    const Ranges all{{0, 0x60}, {0x62, 0x63}, {0x66, 0x10ffff}};
    struct Case {
        ListOperation operation;
        const std::int32_t* other;
        std::int8_t polarity;
        Ranges expected;
    };
    const Case cases[] = {
        {add, y, 0, {{0x61, 0x65}}}, {add, y, 1, {{0x61, 0x61}}}, {add, y, 2, {{0x64, 0x65}}}, {add, y, 3, {{0x62, 0x63}}},
        {retain, y, 0, {{0x62, 0x63}}}, {retain, y, 1, {{0x64, 0x65}}}, {retain, y, 2, {{0x61, 0x61}}}, {retain, y, 3, {{0x61, 0x65}}},
        {exclusiveOr, y, 0, {{0x61, 0x61}, {0x64, 0x65}}}, {exclusiveOr, y, 1, all}, {exclusiveOr, y, 2, all},
        {exclusiveOr, y, 3, {{0x61, 0x61}, {0x64, 0x65}}}, {add, z, 0, {{0, 0x63}}}, {add, z, 1, {{0x62, 0x63}}}, {add, z, 2, {{0, 0x60}}},
        {add, z, 3, {{0x61, 0x61}}}, {retain, z, 0, {{0x61, 0x61}}}, {retain, z, 1, {{0, 0x60}}}, {retain, z, 2, {{0x62, 0x63}}},
        {retain, z, 3, {{0, 0x63}}}, {exclusiveOr, z, 0, {{0, 0x60}, {0x62, 0x63}}}, {exclusiveOr, z, 1, {{0x61, 0x63}}},
        {exclusiveOr, z, 2, {{0x61, 0x63}}}, {exclusiveOr, z, 3, {{0, 0x60}, {0x62, 0x63}}},
    };
    const StringMemory zz(u"zz");
    for (const auto& item : cases) {
        SetMemory memory;
        _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(memory.get(), 0x61, 0x63);
        _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(memory.get(), zz.get());
        item.operation(memory.get(), item.other, 3, item.polarity);
        Expect(RangesOf(memory.get()) == item.expected, "list operation result");
        ExpectInt(_ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(memory.get()), 1, "list operations keep strings");
        _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(memory.get());
    }
    SetMemory memory;
    void* set = memory.get();
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(set, 0x61, 0x63);
    add(set, nullptr, 0, 0);
    Expect(RangesOf(set) == Ranges{{0x61, 0x63}}, "add ignores a null list");
    Expect(Rejects([&] { retain(set, nullptr, 0, 0); }), "retain rejects a null list");
    const std::int32_t unordered[] = {0x62, 0x62, High};
    const std::int32_t outside[] = {0x62, High + 1};
    Expect(Rejects([&] { exclusiveOr(set, unordered, 3, 0); }), "a list that does not increase is rejected");
    Expect(Rejects([&] { add(set, outside, 2, 0); }), "a list past U+10FFFF is rejected");
    Expect(Rejects([&] { add(set, y, 3, 4); }), "an unknown polarity is rejected");
    _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(set);
    add(set, y, 3, 0);
    retain(set, nullptr, 0, 0);
    Expect(RangesOf(set) == Ranges{{0x61, 0x63}}, "a frozen set ignores list operations");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(set);
}

std::int8_t APS5_VABI DigitFilter(std::int32_t c, void* context) {
    ++*static_cast<int*>(context);
    return (c >= 0x33 && c <= 0x36) || c >= 0x103;
}

void Filtering() {
    using ApplyFilter = void (APS5_VABI*)(void*, std::int8_t (APS5_VABI*)(std::int32_t, void*), void*, const void*, std::int32_t*);
    const ApplyFilter apply = &_ZN6icu_6810UnicodeSet11applyFilterEPFaiPvES1_PKS0_R10UErrorCode_nid_postfix;
    SetMemory inclusions, target;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(inclusions.get(), 0x30, 0x39);
    _ZN6icu_6810UnicodeSet3addEii_nid_postfix(inclusions.get(), 0x100, 0x105);
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(target.get(), 0x41, 0x41);
    const StringMemory xy(u"xy");
    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(target.get(), xy.get());
    int calls = 0;
    std::int32_t error = IllegalArgument;
    apply(target.get(), DigitFilter, &calls, inclusions.get(), &error);
    ExpectInt(calls, 0, "a failing status calls no filter");
    ExpectInt(_ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(target.get()), 2, "a failing status keeps the set");
    error = Success;
    apply(target.get(), DigitFilter, &calls, inclusions.get(), &error);
    ExpectInt(error, Success, "applyFilter status");
    ExpectInt(calls, 16, "the filter sees every inclusion code point");
    Expect(RangesOf(target.get()) == Ranges{{0x33, 0x36}, {0x103, 0x10ffff}}, "an open range runs to U+10FFFF");
    ExpectInt(_ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(target.get()), 0, "applyFilter clears strings");
    calls = 0;
    apply(inclusions.get(), DigitFilter, &calls, inclusions.get(), &error);
    ExpectInt(calls, 0, "inclusions that are the set itself are cleared first");
    ExpectInt(_ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(inclusions.get()), 1, "the set is empty");
    USet* open = uset_openEmpty_nid_postfix();
    uset_addRange_nid_postfix(open, 0x32, 0x34);
    apply(target.get(), DigitFilter, &calls, open, &error);
    Expect(RangesOf(target.get()) == Ranges{{0x33, 0x10ffff}}, "inclusions from uset_openEmpty");
    _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(target.get());
    apply(target.get(), DigitFilter, &calls, open, &error);
    ExpectInt(error, Success, "a frozen set keeps the status");
    Expect(RangesOf(target.get()) == Ranges{{0x33, 0x10ffff}}, "a frozen set does not change");
    Expect(Rejects([&] { apply(target.get(), DigitFilter, &calls, open, nullptr); }), "a null status is rejected");
    uset_close_nid_postfix(open);
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(inclusions.get());
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(target.get());
}

void IntPropertyValues() {
    using Apply = USet* (APS5_VABI*)(USet*, std::int32_t, std::int32_t, std::int32_t*);
    const Apply apply = &_ZN6icu_6810UnicodeSet21applyIntPropertyValueE9UPropertyiR10UErrorCode_nid_postfix;
    constexpr std::int32_t AsciiHexDigit = 1;
    constexpr std::int32_t Script = 0x100a;
    constexpr std::int32_t Greek = 14;
    SetMemory memory, frozen;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(memory.get(), 0x41, 0x41);
    auto* set = static_cast<USet*>(memory.get());
    std::int32_t error = IllegalArgument;
    Expect(apply(set, AsciiHexDigit, 1, &error) == set, "applyIntPropertyValue returns the guest set");
    ExpectInt(error, IllegalArgument, "a failing status is kept");
    Expect(RangesOf(set) == Ranges{{0x41, 0x41}}, "a failing status keeps the set");
    error = Success;
    apply(set, AsciiHexDigit, 1, &error);
    ExpectInt(error, Success, "applyIntPropertyValue status");
    Expect(RangesOf(set) == Ranges{{0x30, 0x39}, {0x41, 0x46}, {0x61, 0x66}}, "ASCII_Hex_Digit on a guest-constructed set");
    apply(set, AsciiHexDigit, 0, &error);
    Expect(RangesOf(set) == Ranges{{0, 0x2f}, {0x3a, 0x40}, {0x47, 0x60}, {0x67, 0x10ffff}}, "value 0 selects the complement");
    apply(set, Script, Greek, &error);
    ExpectInt(error, Success, "Script status");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x3b1), 1, "Script=Greek contains alpha");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x41), 0, "Script=Greek does not contain A");
    apply(set, 0x6000, 0, &error);
    ExpectInt(error, IllegalArgument, "an unknown property is rejected");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x3b1), 1, "an unknown property keeps the set");
    Expect(Rejects([&] { apply(set, AsciiHexDigit, 1, nullptr); }), "a null status is rejected");
    Expect(memory.CanaryIntact(), "applyIntPropertyValue stays inside the object");
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(frozen.get(), 0x41, 0x41);
    _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(frozen.get());
    error = Success;
    apply(static_cast<USet*>(frozen.get()), AsciiHexDigit, 1, &error);
    ExpectInt(error, Success, "a frozen set keeps the status");
    Expect(RangesOf(frozen.get()) == Ranges{{0x41, 0x41}}, "a frozen set does not change");
    Expect(frozen.Frozen(), "the set stays frozen");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(memory.get());
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(frozen.get());
}

void PropertyAliases() {
    using Apply = void* (APS5_VABI*)(void*, const void*, const void*, std::int32_t*);
    const Apply apply = &_ZN6icu_6810UnicodeSet18applyPropertyAliasERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix;
    SetMemory memory, frozen;
    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(memory.get(), 0x41, 0x43);
    void* set = memory.get();
    const StringMemory xy(u"xy"), empty(u""), script(u"Script"), greek(u"Greek");
    const StringMemory gcHeap(u"      General_Category      "), luHeap(u"      Uppercase_Letter      ");
    const StringMemory name(u"Name"), latinA(u"LATIN CAPITAL LETTER A");
    const StringMemory ascii(u"ASCII"), badProp(u"NoSuchProperty"), badValue(u"NoSuchScript"), nonInvariant(u"\u00e9");

    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, xy.get());
    std::int32_t error = Success;
    Expect(apply(set, script.get(), greek.get(), &error) == set, "applyPropertyAlias returns the guest set");
    ExpectInt(error, Success, "Script/Greek status");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x3b1), 1, "Script=Greek contains alpha");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x3a9), 1, "Script=Greek contains omega");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x41), 0, "Script=Greek replaces prior ranges");
    ExpectInt(_ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(set), 0, "Script=Greek replaces prior strings");

    Expect(apply(set, gcHeap.get(), luHeap.get(), &error) == set, "heap-backed property alias returns this");
    ExpectInt(error, Success, "General_Category/Uppercase_Letter status");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x41), 1, "gc=Lu contains A");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x391), 1, "gc=Lu contains Alpha");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x61), 0, "gc=Lu excludes a");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(set, 0x3b1), 0, "gc=Lu replaces prior Script=Greek");

    Expect(apply(set, name.get(), latinA.get(), &error) == set, "Name alias returns this");
    ExpectInt(error, Success, "Name alias status");
    Expect(RangesOf(set) == Ranges{{0x41, 0x41}}, "Name alias selects the named character");

    Expect(apply(set, ascii.get(), empty.get(), &error) == set, "ASCII shorthand returns this");
    ExpectInt(error, Success, "ASCII shorthand status");
    Expect(RangesOf(set) == Ranges{{0, 0x7f}}, "ASCII shorthand ranges");

    _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(set, xy.get());
    for (const auto& [prop, value] : {std::pair{badProp.get(), empty.get()}, std::pair{script.get(), badValue.get()},
                                      std::pair{nonInvariant.get(), empty.get()}, std::pair{empty.get(), empty.get()}}) {
        error = Success;
        Expect(apply(set, prop, value, &error) == set, "invalid alias returns this");
        ExpectInt(error, IllegalArgument, "invalid alias sets U_ILLEGAL_ARGUMENT_ERROR");
        Expect(RangesOf(set) == Ranges{{0, 0x7f}}, "invalid alias preserves code points");
        ExpectInt(_ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(set, xy.get()), 1,
                  "invalid alias preserves strings");
    }

    error = BufferOverflow;
    Expect(apply(set, script.get(), greek.get(), &error) == set, "preset failure returns this");
    ExpectInt(error, BufferOverflow, "preset failure keeps the error code");
    Expect(RangesOf(set) == Ranges{{0, 0x7f}}, "preset failure preserves code points");
    ExpectInt(_ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(set, xy.get()), 1,
              "preset failure preserves strings");

    _ZN6icu_6810UnicodeSet10setToBogusEv_nid_postfix(set);
    ExpectInt(memory.Flags(), 1, "setToBogus sets the inline flag");
    error = Success;
    apply(set, badProp.get(), empty.get(), &error);
    ExpectInt(error, IllegalArgument, "invalid alias on a bogus set fails");
    ExpectInt(memory.Flags(), 1, "invalid alias keeps the inline bogus flag");
    error = Success;
    apply(set, ascii.get(), empty.get(), &error);
    ExpectInt(error, Success, "valid alias clears bogus status");
    ExpectInt(memory.Flags(), 0, "valid alias syncs inline bogus flag");
    Expect(RangesOf(set) == Ranges{{0, 0x7f}}, "valid alias after bogus sets ranges");

    _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(frozen.get(), 0x41, 0x41);
    _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(frozen.get());
    error = Success;
    Expect(apply(frozen.get(), ascii.get(), empty.get(), &error) == frozen.get(), "frozen set returns this");
    ExpectInt(error, Success, "frozen set keeps the status");
    Expect(RangesOf(frozen.get()) == Ranges{{0x41, 0x41}}, "frozen set does not change");
    Expect(frozen.Frozen(), "the set stays frozen");

    error = Success;
    const USet* space = u_getBinaryPropertySet_nid_postfix(WhiteSpace, &error);
    Expect(apply(const_cast<USet*>(space), ascii.get(), empty.get(), &error) == static_cast<const void*>(space),
           "borrowed property set returns this");
    ExpectInt(error, Success, "borrowed property set keeps the status");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(space, 0x20), 1, "borrowed property set keeps space");
    ExpectInt(_ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(space, 0x41), 0, "borrowed property set stays unchanged");

    Expect(Rejects([&] { apply(set, ascii.get(), empty.get(), nullptr); }), "a null status is rejected");
    Expect(Rejects([&] { apply(nullptr, ascii.get(), empty.get(), &error); }), "a null set is rejected");
    Expect(Rejects([&] { apply(set, nullptr, empty.get(), &error); }), "a null property is rejected");
    Expect(Rejects([&] { apply(set, ascii.get(), nullptr, &error); }), "a null value is rejected");
    Expect(memory.CanaryIntact(), "applyPropertyAlias stays inside the object");
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(memory.get());
    _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(frozen.get());
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Layout();
    ModelOperations();
    Strings();
    CopiesAndFreezing();
    Serialization();
    Iteration();
    BaseClasses();
    SetsFromTheCInterface();
    Matching();
    ListOperations();
    Filtering();
    IntPropertyValues();
    PropertyAliases();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU UnicodeSet object tests passed");
}
