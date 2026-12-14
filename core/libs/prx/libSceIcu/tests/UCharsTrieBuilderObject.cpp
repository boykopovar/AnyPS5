#include "prx/libSceIcu/UCharsTrieBuilderObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "unicode/ucharstrie.h"
#include "unicode/ucharstriebuilder.h"
#include "unicode/unistr.h"
#include "ustr_imp.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t Fast = 0;
constexpr std::int32_t Small = 1;
constexpr std::size_t BuilderSize = 112;
constexpr std::size_t BuilderSlots = 20;
constexpr std::size_t StringsFlags = 24;
constexpr std::size_t ElementsLength = 92;
constexpr std::size_t UChars = 96;
constexpr std::size_t UCharsCapacity = 104;
constexpr std::size_t UCharsLength = 108;

using Slot = const void*;
using Entries = std::vector<std::pair<std::u16string, std::int32_t>>;
using Destructor = void (APS5_VABI*)(void*);
using IntGetter = std::int32_t (APS5_VABI*)(const void*);
using BoolGetter = std::int8_t (APS5_VABI*)(const void*);
using ElementGetter = std::int32_t (APS5_VABI*)(const void*, std::int32_t);
using WriteUnit = std::int32_t (APS5_VABI*)(void*, std::int32_t);

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "uchars trie builder object test failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "uchars trie builder object test failed: %s is %lld, expected %lld\n", what, static_cast<long long>(actual),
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

int liveAllocations = 0;
int allocationsBeforeFailure = -1;

void* APS5_VABI HostAllocate(const void*, std::size_t size) {
    if (allocationsBeforeFailure == 0) return nullptr;
    if (allocationsBeforeFailure > 0) --allocationsBeforeFailure;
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

class GuestString {
public:
    explicit GuestString(std::u16string text, bool alias = false) : units(std::move(text)) {
        const auto length = static_cast<std::int32_t>(units.size());
        if (!alias && length <= 27) {
            SetFlags(static_cast<std::int16_t>(2 | (length << 5)));
            std::memcpy(raw + 10, units.data(), units.size() * sizeof(char16_t));
            return;
        }
        if (length <= 0x3ff) {
            SetFlags(static_cast<std::int16_t>(8 | (length << 5)));
        } else {
            SetFlags(static_cast<std::int16_t>(0xffe8));
            std::memcpy(raw + 12, &length, sizeof(length));
        }
        std::memcpy(raw + 16, &length, sizeof(length));
        const char16_t* array = units.data();
        std::memcpy(raw + 24, &array, sizeof(array));
    }

    GuestString(const GuestString&) = delete;
    GuestString& operator=(const GuestString&) = delete;

    const void* get() const {
        return raw;
    }

private:
    void SetFlags(std::int16_t flags) {
        std::memcpy(raw + 8, &flags, sizeof(flags));
    }

    alignas(8) unsigned char raw[64]{};
    std::u16string units;
};

struct alignas(8) BuilderMemory {
    unsigned char bytes[BuilderSize + 16];

    BuilderMemory() {
        std::memset(bytes, 0xa5, sizeof(bytes));
    }

    void* get() {
        return bytes;
    }

    bool CanaryIntact() const {
        return std::all_of(bytes + BuilderSize, bytes + sizeof(bytes), [](unsigned char byte) { return byte == 0xa5; });
    }
};

template <typename T>
T Read(const void* object, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value));
    return value;
}

template <typename T>
void Write(void* object, std::size_t offset, T value) {
    std::memcpy(static_cast<unsigned char*>(object) + offset, &value, sizeof(value));
}

const Slot* Vtable(const void* object) {
    return Read<const Slot*>(object, 0);
}

template <typename TFunction>
TFunction SlotAt(const void* object, std::size_t index) {
    return reinterpret_cast<TFunction>(const_cast<void*>(Vtable(object)[index]));
}

std::u16string Expected(const Entries& entries, std::int32_t option) {
    UErrorCode status = U_ZERO_ERROR;
    icu::UCharsTrieBuilder builder(status);
    for (const auto& [text, value] : entries) builder.add(icu::UnicodeString(text.data(), static_cast<std::int32_t>(text.size())), value, status);
    icu::UnicodeString result;
    builder.buildUnicodeString(option == Fast ? USTRINGTRIE_BUILD_FAST : USTRINGTRIE_BUILD_SMALL, result, status);
    Expect(U_SUCCESS(status), "the host ICU builds the reference trie");
    return {result.getBuffer(), static_cast<std::size_t>(result.length())};
}

void Add(void* builder, const std::u16string& text, std::int32_t value, std::int32_t& status, bool alias = false) {
    const GuestString string{text, alias};
    Expect(_ZN6icu_6817UCharsTrieBuilder3addERKNS_13UnicodeStringEiR10UErrorCode_nid_postfix(builder, string.get(), value, &status) == builder,
           "add returns the builder");
}

std::u16string TakeTrie(void* builder, void* trie) {
    Expect(trie != nullptr, "build returns a trie");
    auto* owned = Read<char16_t*>(trie, 0);
    const auto* units = Read<const char16_t*>(trie, 8);
    Expect(Read<const char16_t*>(trie, 16) == units && Read<std::int32_t>(trie, 24) == -1, "the trie starts at its first unit with no pending match");
    Expect(Read<char16_t*>(builder, UChars) == nullptr && Read<std::int32_t>(builder, UCharsCapacity) == 0, "the trie owns the builder's array");
    Expect(units >= owned, "the trie units lie in the owned array");
    std::u16string result(units, static_cast<std::size_t>(Read<std::int32_t>(builder, UCharsLength)));
    uprv_free_nid_postfix(owned);
    uprv_free_nid_postfix(trie);
    return result;
}

void CheckLookups(const std::u16string& units, const Entries& entries) {
    icu::UCharsTrie trie(units.data());
    for (const auto& [text, value] : entries) {
        trie.reset();
        const UStringTrieResult result = text.empty() ? trie.current() : trie.next(text.data(), static_cast<std::int32_t>(text.size()));
        Expect(USTRINGTRIE_HAS_VALUE(result) && trie.getValue() == value, "every added string maps to its value");
    }
}

std::u16string BuildGuest(const Entries& entries, std::int32_t option, bool alias = false) {
    BuilderMemory memory;
    std::int32_t status = Success;
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(memory.get(), &status);
    for (const auto& [text, value] : entries) Add(memory.get(), text, value, status, alias);
    ExpectInt(status, Success, "adding the strings");
    void* trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(memory.get(), option, &status);
    ExpectInt(status, Success, "building the trie");
    const std::u16string units = TakeTrie(memory.get(), trie);
    Expect(memory.CanaryIntact(), "the builder stays within 112 bytes");
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(memory.get());
    return units;
}

void CheckBuild(const Entries& entries, const char* what) {
    const int before = liveAllocations;
    for (const std::int32_t option : {Fast, Small}) {
        const std::u16string units = BuildGuest(entries, option);
        Expect(units == Expected(entries, option), what);
        CheckLookups(units, entries);
    }
    ExpectInt(liveAllocations, before, "every builder allocation is released");
}

Entries RandomEntries(std::mt19937& random, std::size_t count, std::size_t maxLength, char16_t alphabet) {
    std::map<std::u16string, std::int32_t> unique;
    std::uniform_int_distribution<std::size_t> length(0, maxLength);
    std::uniform_int_distribution<int> unit(0, alphabet - 1);
    std::uniform_int_distribution<std::int32_t> value(std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max());
    std::uniform_int_distribution<int> kind(0, 3);
    while (unique.size() < count) {
        std::u16string text(length(random), u'a');
        for (char16_t& c : text) c = static_cast<char16_t>(u'a' + unit(random));
        const int k = kind(random);
        unique[text] = k == 0 ? static_cast<std::int32_t>(random() % 0x100) : k == 1 ? static_cast<std::int32_t>(random() % 0x10000) : value(random);
    }
    Entries entries(unique.begin(), unique.end());
    std::shuffle(entries.begin(), entries.end(), random);
    return entries;
}

void Builds() {
    CheckBuild({{u"a", 1}}, "a single string");
    CheckBuild({{u"", 7}, {u"a", 1}, {u"ab", 2}, {u"abc", 3}, {u"b", 4}}, "the empty string and prefixes");
    CheckBuild({{u"zebra", 0x3fff}, {u"zeb", 0x4000}, {u"apple", -1}, {u"apply", 0x3ffeffff}, {u"applied", 0x3fff0000}, {u"x", 0x7fffffff}},
               "one, two and three unit values");
    CheckBuild({{u"abcdefghijklmnopqrstuvwxyz0123456789", 1}, {u"abcdefghijklmnopqrstuvwxyz0123456789!", 2}, {u"abcdefghijklmnopqrstuvwxy", 3}},
               "linear matches longer than 16 units");
    std::mt19937 random(0x7472);
    for (int round = 0; round < 40; ++round) {
        const auto entries = RandomEntries(random, 1 + random() % 200, 12, round % 2 ? 4 : 26);
        CheckBuild(entries, "random tries match the 68.2 serialization");
    }
    Entries wide;
    for (char16_t c = 0x100; c < 0x100 + 3000; ++c) wide.emplace_back(std::u16string{c, u'q', u'r'}, c);
    CheckBuild(wide, "3000 first units split into nested branches");
    Entries big;
    std::uniform_int_distribution<int> letter(0, 25);
    for (char16_t first = u'a'; first <= u'j'; ++first) {
        for (int i = 0; i < 1000; ++i) {
            std::u16string text(1, first);
            for (int j = 0; j < 12; ++j) text += static_cast<char16_t>(u'a' + letter(random));
            big.emplace_back(text, i * 7919);
        }
    }
    std::sort(big.begin(), big.end());
    big.erase(std::unique(big.begin(), big.end(), [](const auto& a, const auto& b) { return a.first == b.first; }), big.end());
    std::shuffle(big.begin(), big.end(), random);
    CheckBuild(big, "a trie with jumps past 0xfbff units");
    Expect(BuildGuest(wide, Small, true) == Expected(wide, Small), "aliased and heap strings are read through their array");
    Entries longText{{std::u16string(2000, u'k'), 5}, {std::u16string(1999, u'k') + u'l', 6}};
    CheckBuild(longText, "strings past the short length field");
}

void Layout() {
    const int before = liveAllocations;
    BuilderMemory memory;
    std::int32_t status = Success;
    _ZN6icu_6817UCharsTrieBuilderC2ER10UErrorCode_nid_postfix(memory.get(), &status);
    void* builder = memory.get();
    Expect(memory.CanaryIntact(), "the constructor writes 112 bytes");
    Expect(Read<void*>(builder, 8) == nullptr && Read<void*>(builder, 80) == nullptr && Read<std::int32_t>(builder, 88) == 0 &&
               Read<std::int32_t>(builder, ElementsLength) == 0 && Read<void*>(builder, UChars) == nullptr && Read<std::int32_t>(builder, UCharsLength) == 0,
           "a new builder is empty");
    ExpectInt(Read<std::int16_t>(builder, StringsFlags), 2, "strings starts as an empty stack string");
    ExpectInt(SlotAt<BoolGetter>(builder, 10)(builder), 1, "matchNodesCanHaveValues through the vtable");
    ExpectInt(SlotAt<IntGetter>(builder, 11)(builder), 5, "getMaxBranchLinearSubNodeLength through the vtable");
    ExpectInt(SlotAt<IntGetter>(builder, 12)(builder), 0x30, "getMinLinearMatch through the vtable");
    ExpectInt(SlotAt<IntGetter>(builder, 13)(builder), 0x10, "getMaxLinearMatchLength through the vtable");
    Add(builder, u"hello", 42, status);
    Add(builder, u"help", 43, status);
    ExpectInt(status, Success, "add");
    ExpectInt(Read<std::int32_t>(builder, 88), 1024, "the first add allocates 1024 elements");
    ExpectInt(Read<std::int32_t>(builder, ElementsLength), 2, "two elements");
    ExpectInt(Read<std::int16_t>(builder, StringsFlags), static_cast<std::int16_t>(2 | (11 << 5)), "strings holds a length unit and the text of each");
    ExpectInt(SlotAt<ElementGetter>(builder, 3)(builder, 1), 4, "getElementStringLength through the vtable");
    ExpectInt(SlotAt<ElementGetter>(builder, 5)(builder, 0), 42, "getElementValue through the vtable");
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder14getElementUnitEii_nid_postfix(builder, 1, 3), u'p', "getElementUnit");
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder14getElementUnitEii_nid_postfix(builder, 1, 4), 0xffff, "getElementUnit past the strings");
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder21getLimitOfLinearMatchEiii_nid_postfix(builder, 0, 1, 0), 3, "getLimitOfLinearMatch");
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder17countElementUnitsEiii_nid_postfix(builder, 0, 2, 3), 2, "countElementUnits");
    Add(builder, std::u16string(40, u'z'), 44, status);
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder26indexOfElementWithNextUnitEiiDs_nid_postfix(builder, 0, 0, u'h'), 2, "indexOfElementWithNextUnit");
    ExpectInt(_ZNK6icu_6817UCharsTrieBuilder23skipElementsBySomeUnitsEiii_nid_postfix(builder, 0, 0, 1), 2, "skipElementsBySomeUnits");
    Expect((Read<std::int16_t>(builder, StringsFlags) & 4) != 0, "a long text moves strings to a reference counted array");
    SlotAt<Destructor>(builder, 0)(builder);
    ExpectInt(liveAllocations, before, "the destructor frees the elements and strings");
    ExpectInt(Read<std::int16_t>(builder, StringsFlags) & 4, 4, "the destructor leaves the fields alone");

    void* object = uprv_malloc_nid_postfix(BuilderSize);
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(object, &status);
    Add(object, u"heap", 1, status);
    void* trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(object, Small, &status);
    TakeTrie(object, trie);
    SlotAt<Destructor>(object, 1)(object);
    ExpectInt(liveAllocations, before, "the deleting destructor frees the builder");

    alignas(8) unsigned char base[24];
    std::memset(base, 0xa5, sizeof(base));
    _ZN6icu_6817StringTrieBuilderC2Ev_nid_postfix(base);
    const Slot* table = Vtable(base);
    Expect(Read<void*>(base, 8) == nullptr && base[16] == 0xa5, "StringTrieBuilder writes its vtable and a null node table");
    for (std::size_t i = 4; i < BuilderSlots; ++i) Expect(table[i] == table[3], "the StringTrieBuilder members are pure virtual");
    Expect(table[0] != table[3] && table[1] != table[3] && table[2] != table[3], "StringTrieBuilder has destructors and getDynamicClassID");
    _ZN6icu_6817StringTrieBuilderD2Ev_nid_postfix(base);
    Expect(Read<void*>(base, 8) == nullptr, "the StringTrieBuilder destructor leaves no node table");
}

void Errors() {
    const int before = liveAllocations;
    BuilderMemory memory;
    void* builder = memory.get();
    std::int32_t status = IllegalArgument;
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
    Add(builder, u"x", 1, status);
    ExpectInt(Read<std::int32_t>(builder, ElementsLength), 0, "add ignores a failing status");
    Expect(_ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Fast, &status) == nullptr,
           "build ignores a failing status");
    status = Success;
    Expect(_ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Fast, &status) == nullptr, "an empty builder");
    ExpectInt(status, IndexOutOfBounds, "building an empty builder");
    status = Success;
    Add(builder, u"same", 1, status);
    Add(builder, u"same", 2, status);
    Expect(_ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Small, &status) == nullptr, "duplicates");
    ExpectInt(status, IllegalArgument, "building duplicate strings");
    status = Success;
    Add(builder, std::u16string(0x10000, u'w'), 3, status, true);
    ExpectInt(status, IndexOutOfBounds, "a string longer than 0xffff units");
    ExpectInt(Read<std::int32_t>(builder, ElementsLength), 3, "the long string still takes an element, as in 68.2");

    const std::int16_t flags = Read<std::int16_t>(builder, StringsFlags);
    Write<std::int16_t>(builder, StringsFlags, (flags & 1) ? std::int16_t{2} : static_cast<std::int16_t>(flags & 0x1f));
    Write<std::int32_t>(builder, ElementsLength, 0);
    Write<std::int32_t>(builder, UCharsLength, 0);
    status = Success;
    const Entries entries{{u"after", 1}, {u"afterwards", 2}, {u"before", 3}};
    for (const auto& [text, value] : entries) Add(builder, text, value, status);
    void* trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Small, &status);
    ExpectInt(status, Success, "building after the inline clear()");
    Expect(TakeTrie(builder, trie) == Expected(entries, Small), "the inline clear() of 68.2 empties the builder");
    trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Fast, &status);
    ExpectInt(status, Success, "building again");
    Expect(TakeTrie(builder, trie) == Expected(entries, Fast), "a second build serializes the sorted elements again");
    Add(builder, u"late", 4, status);
    ExpectInt(status, NoWritePermission, "add after build");
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, before, "no leaks after the error paths");

    status = Success;
    Expect(Rejects([&] { _ZN6icu_6817UCharsTrieBuilder3addERKNS_13UnicodeStringEiR10UErrorCode_nid_postfix(nullptr, nullptr, 0, &status); }),
           "a null builder is rejected");
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
    Expect(Rejects([&] { _ZN6icu_6817UCharsTrieBuilder3addERKNS_13UnicodeStringEiR10UErrorCode_nid_postfix(builder, nullptr, 0, &status); }),
           "a null string is rejected");
    Expect(Rejects([&] { _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Fast, nullptr); }),
           "a null status is rejected");
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, before, "rejected calls leave nothing behind");
}

void AllocationFailures() {
    const int before = liveAllocations;
    const Entries entries = [] {
        std::mt19937 random(11);
        return RandomEntries(random, 60, 30, 5);
    }();
    for (const std::int32_t option : {Fast, Small}) {
        bool succeeded = false;
        for (int limit = 0; !succeeded; ++limit) {
            BuilderMemory memory;
            void* builder = memory.get();
            std::int32_t status = Success;
            _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
            allocationsBeforeFailure = limit;
            for (const auto& [text, value] : entries) Add(builder, text, value, status);
            void* trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, option, &status);
            allocationsBeforeFailure = -1;
            if (status == Success) {
                Expect(TakeTrie(builder, trie) == Expected(entries, option), "the trie built after allocation failures were survived");
                succeeded = true;
            } else {
                ExpectInt(status, MemoryAllocationError, "a failed allocation reports U_MEMORY_ALLOCATION_ERROR");
                Expect(trie == nullptr, "no trie after a failed allocation");
            }
            _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
            ExpectInt(liveAllocations, before, "a failed allocation leaks nothing");
        }
    }
}

int writeCalls = 0;
WriteUnit originalWrite = nullptr;

std::int32_t APS5_VABI CountingWrite(void* builder, std::int32_t unit) {
    ++writeCalls;
    return originalWrite(builder, unit);
}

void VirtualDispatch() {
    const int before = liveAllocations;
    BuilderMemory memory;
    void* builder = memory.get();
    std::int32_t status = Success;
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
    const Slot* table = Vtable(builder);
    Slot copy[BuilderSlots + 2];
    std::memcpy(copy, table - 2, sizeof(copy));
    originalWrite = reinterpret_cast<WriteUnit>(const_cast<void*>(copy[2 + 15]));
    copy[2 + 15] = reinterpret_cast<Slot>(&CountingWrite);
    Write<const Slot*>(builder, 0, copy + 2);
    const Entries entries{{u"one", 1}, {u"only", 2}, {u"two", 3}, {u"three", 4}, {u"four", 5}, {u"five", 6}, {u"six", 7}};
    for (const auto& [text, value] : entries) Add(builder, text, value, status);
    for (const std::int32_t option : {Fast, Small}) {
        writeCalls = 0;
        void* trie = _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, option, &status);
        ExpectInt(status, Success, "building through an overriding vtable");
        Expect(writeCalls > 0, "the builder writes single units through its vtable");
        Expect(TakeTrie(builder, trie) == Expected(entries, option), "an override that forwards keeps the result");
    }
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, before, "the overriding builder releases everything");
}

void Writes() {
    const int before = liveAllocations;
    BuilderMemory memory;
    void* builder = memory.get();
    std::int32_t status = Success;
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
    Add(builder, u"k", 9, status);
    _ZN6icu_6817UCharsTrieBuilder11buildUCharsE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(builder, Fast, &status);
    ExpectInt(status, Success, "buildUChars");
    const auto tail = [builder](std::int32_t count) {
        const auto* uchars = Read<const char16_t*>(builder, UChars);
        const std::int32_t start = Read<std::int32_t>(builder, UCharsCapacity) - Read<std::int32_t>(builder, UCharsLength);
        return std::u16string(uchars + start, static_cast<std::size_t>(count));
    };
    const std::int32_t length = Read<std::int32_t>(builder, UCharsLength);
    ExpectInt(_ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix(builder, length - 5), length + 1, "a one unit delta");
    Expect(tail(1) == std::u16string{5}, "a one unit delta is the delta");
    std::int32_t now = Read<std::int32_t>(builder, UCharsLength);
    _ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix(builder, now - 0x10000);
    Expect(tail(2) == std::u16string{0xfc01, 0}, "a two unit delta");
    now = Read<std::int32_t>(builder, UCharsLength);
    _ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix(builder, now - 0x04000000);
    Expect(tail(3) == std::u16string{0xffff, 0x0400, 0}, "a three unit delta");
    _ZN6icu_6817UCharsTrieBuilder18writeValueAndFinalEia_nid_postfix(builder, 0x12345, 1);
    Expect(tail(2) == std::u16string{0xc001, 0x2345}, "a final two unit value");
    _ZN6icu_6817UCharsTrieBuilder18writeValueAndFinalEia_nid_postfix(builder, -2, 0);
    Expect(tail(3) == std::u16string{0x7fff, 0xffff, 0xfffe}, "a negative value");
    _ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix(builder, 1, 0x100, 3);
    Expect(tail(2) == std::u16string{0x4043, 0x0100}, "a two unit node value");
    _ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix(builder, 1, 0x1000000, 2);
    Expect(tail(3) == std::u16string{0x7fc2, 0x0100, 0}, "a three unit node value");
    _ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix(builder, 0, 99, 0x31);
    Expect(tail(1) == std::u16string{0x31}, "a node without a value");
    const char16_t units[] = {u'p', u'q', u'r'};
    _ZN6icu_6817UCharsTrieBuilder5writeEPKDsi_nid_postfix(builder, units, 3);
    Expect(tail(3) == u"pqr", "write(const char16_t*, int)");
    now = Read<std::int32_t>(builder, UCharsLength);
    Expect(_ZN6icu_6817UCharsTrieBuilder14ensureCapacityEi_nid_postfix(builder, 5000) == 1, "ensureCapacity");
    ExpectInt(Read<std::int32_t>(builder, UCharsCapacity), 8192, "ensureCapacity doubles past the length");
    Expect(tail(3) == u"pqr" && Read<std::int32_t>(builder, UCharsLength) == now, "ensureCapacity keeps the written units");
    allocationsBeforeFailure = 0;
    Expect(_ZN6icu_6817UCharsTrieBuilder14ensureCapacityEi_nid_postfix(builder, 20000) == 0, "ensureCapacity fails without memory");
    allocationsBeforeFailure = -1;
    Expect(Read<void*>(builder, UChars) == nullptr && Read<std::int32_t>(builder, UCharsCapacity) == 0, "a failed ensureCapacity drops the array");
    ExpectInt(_ZN6icu_6817UCharsTrieBuilder5writeEi_nid_postfix(builder, 1), now, "write after a failed ensureCapacity writes nothing");
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, before, "the write tests release everything");
}

void Nodes() {
    const int before = liveAllocations;
    BuilderMemory memory;
    void* builder = memory.get();
    std::int32_t status = Success;
    _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(builder, &status);
    Add(builder, u"xyzzy", 1, status);
    Add(builder, u"axyzzy", 2, status);
    _ZN6icu_6817StringTrieBuilder20createCompactBuilderEiR10UErrorCode_nid_postfix(builder, 16, &status);
    Expect(Read<void*>(builder, 8) != nullptr, "createCompactBuilder opens the node table");
    void* five = _ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(builder, 5, &status);
    Expect(_ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(builder, 5, &status) == five, "equal final values share a node");
    void* six = _ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(builder, 6, &status);
    Expect(six != five, "different final values get different nodes");
    ExpectInt(_ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(five), static_cast<std::int32_t>(0x111111u * 37u + 5u), "the final value hash");
    ExpectInt(_ZN6icu_6817StringTrieBuilder10equalNodesEPKvS2__nid_postfix(five, six), 0, "different final values differ");
    void* first = _ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix(builder, 0, 1, 3, five);
    void* second = _ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix(builder, 1, 2, 3, five);
    const auto textHash = static_cast<std::uint32_t>(ustr_hashUCharsN(u"yzz", 3));
    const std::uint32_t hash = ((0x333333u * 37u + 3u) * 37u + static_cast<std::uint32_t>(_ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(five))) * 37u +
                               textHash;
    ExpectInt(_ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(first), static_cast<std::int32_t>(hash), "the linear match hash");
    ExpectInt(_ZN6icu_6817StringTrieBuilder10equalNodesEPKvS2__nid_postfix(first, second), 1, "equal linear matches from different strings");
    Expect(_ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(builder, first, &status) == first, "registering a new node");
    const int withSecond = liveAllocations;
    Expect(_ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(builder, second, &status) == first,
           "registering an equal node returns the first");
    ExpectInt(liveAllocations, withSecond - 1, "the equal node is deleted");
    const int withoutSecond = liveAllocations;
    status = IllegalArgument;
    void* third = _ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix(builder, 0, 0, 2, six);
    Expect(_ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(builder, third, &status) == nullptr,
           "registerNode with a failing status");
    ExpectInt(liveAllocations, withoutSecond, "registerNode deletes the node when the status fails");
    status = Success;
    Expect(_ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(builder, nullptr, &status) == nullptr, "a null node");
    ExpectInt(status, MemoryAllocationError, "a null node is a failed allocation");
    status = Success;
    _ZN6icu_6817StringTrieBuilder20deleteCompactBuilderEv_nid_postfix(builder);
    Expect(Read<void*>(builder, 8) == nullptr, "deleteCompactBuilder clears the node table");
    _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(builder);
    ExpectInt(liveAllocations, before, "deleteCompactBuilder deletes the registered nodes");
}

void* OldString(unsigned char* raw, std::int32_t references) {
    auto* block = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t) + 8 * sizeof(char16_t)));
    Expect(block != nullptr, "allocating the old string buffer");
    block[0] = references;
    auto* array = reinterpret_cast<char16_t*>(block + 1);
    const std::u16string old = u"old";
    std::memcpy(array, old.data(), old.size() * sizeof(char16_t));
    Write<std::uint64_t>(raw, 0, 0x1122334455667788);
    Write<std::int16_t>(raw, 8, static_cast<std::int16_t>(4 | (3 << 5)));
    Write<std::int32_t>(raw, 16, 8);
    Write<char16_t*>(raw, 24, array);
    return block;
}

void CheckAlias(const unsigned char* raw, const void* builder, const std::u16string& expected) {
    const auto length = static_cast<std::int32_t>(expected.size());
    ExpectInt(Read<std::uint64_t>(raw, 0), 0x1122334455667788, "the result keeps its vtable");
    if (length <= 0x3ff) {
        ExpectInt(Read<std::int16_t>(raw, 8), static_cast<std::int16_t>(8 | (length << 5)), "a short read-only alias");
    } else {
        ExpectInt(Read<std::int16_t>(raw, 8), static_cast<std::int16_t>(0xffe8), "a long read-only alias");
        ExpectInt(Read<std::int32_t>(raw, 12), length, "the long length");
    }
    ExpectInt(Read<std::int32_t>(raw, 16), length, "the alias capacity is the trie length");
    const auto* uchars = Read<const char16_t*>(builder, UChars);
    const auto capacity = Read<std::int32_t>(builder, UCharsCapacity);
    ExpectInt(Read<std::int32_t>(builder, UCharsLength), length, "the builder keeps the trie");
    Expect(Read<const char16_t*>(raw, 24) == uchars + (capacity - length), "the result aliases the builder's units");
    Expect(std::u16string(Read<const char16_t*>(raw, 24), expected.size()) == expected, "the result holds the trie units");
}

void BuildsUnicodeString() {
    const int before = liveAllocations;
    const Entries small{{u"ab", 1}, {u"abc", 0x12345}, {u"b", -3}, {u"xyz", 0x7fffffff}};
    const Entries large{{std::u16string(1500, u'x'), 7}, {u"y", 8}};
    for (const Entries* entries : {&small, &large}) {
        for (const std::int32_t option : {Fast, Small}) {
            const std::u16string expected = Expected(*entries, option);
            BuilderMemory memory;
            std::int32_t status = Success;
            _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(memory.get(), &status);
            alignas(8) unsigned char result[64];
            std::memset(result, 0x5c, sizeof(result));
            OldString(result, 1);
            unsigned char untouched[64];
            std::memcpy(untouched, result, sizeof(result));
            Expect(_ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
                       memory.get(), option, result, &status) == result,
                   "buildUnicodeString returns the result");
            ExpectInt(status, IndexOutOfBounds, "an empty builder");
            Expect(std::memcmp(result, untouched, sizeof(result)) == 0, "a failed build leaves the result alone");

            status = Success;
            for (const auto& [text, value] : *entries) Add(memory.get(), text, value, status);
            status = IllegalArgument;
            _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
                memory.get(), option, result, &status);
            ExpectInt(status, IllegalArgument, "a failed status stays");
            Expect(std::memcmp(result, untouched, sizeof(result)) == 0 && Read<char16_t*>(memory.get(), UChars) == nullptr,
                   "a failed status builds nothing");

            status = Success;
            const int withOld = liveAllocations;
            _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
                memory.get(), option, result, &status);
            ExpectInt(status, Success, "building into a string");
            ExpectInt(liveAllocations, withOld, "the old buffer is released and the builder array allocated");
            CheckAlias(result, memory.get(), expected);
            CheckLookups(expected, *entries);

            alignas(8) unsigned char shared[64];
            std::memset(shared, 0x5c, sizeof(shared));
            auto* block = static_cast<std::int32_t*>(OldString(shared, 2));
            _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
                memory.get(), option, shared, &status);
            ExpectInt(status, Success, "building again");
            ExpectInt(block[0], 1, "a shared buffer loses one reference");
            CheckAlias(shared, memory.get(), expected);
            uprv_free_nid_postfix(block);

            alignas(8) unsigned char open[64];
            std::memset(open, 0x5c, sizeof(open));
            block = static_cast<std::int32_t*>(OldString(open, 1));
            Write<std::int16_t>(open, 8, static_cast<std::int16_t>(4 | 16 | (3 << 5)));
            unsigned char openBefore[64];
            std::memcpy(openBefore, open, sizeof(open));
            _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(
                memory.get(), option, open, &status);
            ExpectInt(status, Success, "building beside an open buffer");
            Expect(std::memcmp(open, openBefore, sizeof(open)) == 0 && block[0] == 1, "a string with an open buffer stays as it is");
            uprv_free_nid_postfix(block);

            Expect(memory.CanaryIntact(), "the builder stays within 112 bytes");
            _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(memory.get());
        }
    }
    ExpectInt(liveAllocations, before, "every buffer is released");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, HostAllocate, HostReallocate, HostRelease, &status);
    Expect(status == Success, "u_setMemoryFunctions");
    Layout();
    Builds();
    Errors();
    AllocationFailures();
    VirtualDispatch();
    Writes();
    Nodes();
    BuildsUnicodeString();
    ExpectInt(liveAllocations, 0, "every object from uprv_malloc is released");
    std::puts("guest ICU UCharsTrieBuilder object tests passed");
}
