#include "prx/libSceIcu/UCharsTrie.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/appendable.h"
#include "unicode/ucharstrie.h"
#include "unicode/ucharstriebuilder.h"
#include "unicode/unistr.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <random>
#include <set>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU UCharsTrie check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

int liveAllocations = 0;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    ++liveAllocations;
    return std::malloc(size);
}

void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveAllocations;
    std::free(memory);
}

std::int8_t APS5_VABI AppendUnit(Icu::Appendable* output, char16_t unit);
std::int8_t APS5_VABI Reserve(Icu::Appendable* output, std::int32_t capacity);

const std::array<const void*, 8> Vtable = {nullptr, nullptr, nullptr, reinterpret_cast<const void*>(AppendUnit), nullptr, nullptr, reinterpret_cast<const void*>(Reserve), nullptr};

struct Output {
    const void* const* vtable = Vtable.data();
    std::u16string text;
    std::int32_t reserved = 0;

    Icu::Appendable* Guest() { return reinterpret_cast<Icu::Appendable*>(this); }
};

std::int8_t APS5_VABI AppendUnit(Icu::Appendable* output, char16_t unit) {
    reinterpret_cast<Output*>(output)->text += unit;
    return 1;
}

std::int8_t APS5_VABI Reserve(Icu::Appendable* output, std::int32_t capacity) {
    auto* self = reinterpret_cast<Output*>(output);
    Require(self->reserved == 0 && self->text.empty());
    self->reserved = capacity;
    return 1;
}

class NativeOutput : public icu::Appendable {
public:
    UBool appendCodeUnit(char16_t unit) override {
        text += unit;
        return true;
    }

    UBool reserveAppendCapacity(std::int32_t capacity) override {
        reserved = capacity;
        return true;
    }

    std::u16string text;
    std::int32_t reserved = 0;
};

struct Pair {
    explicit Pair(const char16_t* data) : guest{nullptr, data, data, -1}, native(data) {}

    Pair(const Pair& other) : native(other.native) { _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(&guest, &other.guest); }

    std::int32_t Next(const char16_t* text, std::int32_t length) {
        const Icu::ConstChar16Ptr pointer{text};
        return _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(&guest, &pointer, length);
    }

    void Check(std::int32_t result, std::int32_t expected, std::source_location location = std::source_location::current()) {
        Require(result == expected, location);
        Require(_ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(&guest) == native.current(), location);
        if (expected == USTRINGTRIE_NO_MATCH) {
            Require(!guest.position, location);
            return;
        }
        const auto offset = static_cast<std::uint64_t>(guest.position - guest.units);
        Require((static_cast<std::uint64_t>(guest.remainingMatchLength + 2) << 59 | offset) == native.getState64(), location);
        if (expected == USTRINGTRIE_FINAL_VALUE) {
            Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(guest.position + 1, *guest.position & 0x7fff) == native.getValue(), location);
        }
        std::int32_t value = 0x55555555;
        std::int32_t expectedValue = 0x55555555;
        const auto unique = _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(guest.position + guest.remainingMatchLength + 1, 0, &value);
        Require((unique != 0) == (native.hasUniqueValue(expectedValue) != 0) && value == expectedValue, location);
        Output output;
        NativeOutput nativeOutput;
        const auto count = _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(&guest, output.Guest());
        Require(count == native.getNextUChars(nativeOutput), location);
        Require(output.text == nativeOutput.text && output.reserved == nativeOutput.reserved, location);
    }

    Icu::UCharsTrie guest{};
    icu::UCharsTrie native;
};

struct Data {
    explicit Data(UErrorCode status = U_ZERO_ERROR) : builder(status) { Require(U_SUCCESS(status)); }

    void Add(const std::u16string& key, std::int32_t value) {
        if (!keys.insert(key).second) return;
        UErrorCode status = U_ZERO_ERROR;
        builder.add(icu::UnicodeString(key.data(), static_cast<std::int32_t>(key.size())), value, status);
        Require(U_SUCCESS(status));
    }

    const char16_t* Build(UStringTrieBuildOption option) {
        UErrorCode status = U_ZERO_ERROR;
        builder.buildUnicodeString(option, built, status);
        Require(U_SUCCESS(status));
        return built.getBuffer();
    }

    icu::UCharsTrieBuilder builder;
    icu::UnicodeString built;
    std::set<std::u16string> keys;
};

void Walk(const char16_t* data, const std::u16string& key, std::size_t split, std::int32_t extra) {
    Pair units(data);
    for (std::size_t index = 0; index < key.size(); ++index) {
        Pair miss(units);
        miss.Check(_ZN6icu_6810UCharsTrie4nextEi_nid_postfix(&miss.guest, extra), miss.native.next(extra));
        const std::int32_t unit = key[index];
        if (index == 0) units.Check(_ZN6icu_6810UCharsTrie5firstEi_nid_postfix(&units.guest, unit), units.native.first(unit));
        else units.Check(_ZN6icu_6810UCharsTrie4nextEi_nid_postfix(&units.guest, unit), units.native.next(unit));
    }
    const auto past = _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(&units.guest, extra);
    units.Check(past, units.native.next(extra));

    Pair points(data);
    const icu::UnicodeString string(key.data(), static_cast<std::int32_t>(key.size()));
    for (std::int32_t index = 0; index < string.length(); index = string.moveIndex32(index, 1)) {
        const auto point = string.char32At(index);
        if (index == 0) points.Check(_ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(&points.guest, point), points.native.firstForCodePoint(point));
        else points.Check(_ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(&points.guest, point), points.native.nextForCodePoint(point));
    }

    Pair text(data);
    const auto head = static_cast<std::int32_t>(split);
    text.Check(text.Next(key.data(), head), text.native.next(key.data(), head));
    if (text.guest.position) {
        const auto state = text.native.getState64();
        Pair resumed(data);
        Require(_ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(&resumed.guest, state) == &resumed.guest);
        resumed.native.resetToState64(state);
        resumed.Check(resumed.Next(key.c_str() + split, -1), resumed.native.next(key.c_str() + split, -1));
    }
    Pair longer(data);
    const auto extended = key + static_cast<char16_t>(extra);
    const auto length = static_cast<std::int32_t>(extended.size());
    longer.Check(longer.Next(extended.data(), length), longer.native.next(extended.data(), length));
}

char16_t UnitFrom(std::mt19937& random, int alphabet) {
    if (alphabet < 1000) return static_cast<char16_t>(u'a' + random() % alphabet);
    return static_cast<char16_t>(1 + random() % 0xffff);
}

std::int32_t Compare(std::mt19937& random, int count, int alphabet, int longest, int values) {
    Data data;
    data.Add(u"", static_cast<std::int32_t>(random()));
    while (static_cast<int>(data.keys.size()) < count) {
        std::u16string key(1 + random() % longest, u'\0');
        for (auto& unit : key) unit = UnitFrom(random, alphabet);
        if (random() % 4 == 0) key += u"\xd83d\xde00";
        data.Add(key, values == 0 ? static_cast<std::int32_t>(random()) >> (random() % 32) : static_cast<std::int32_t>(random() % values));
    }
    std::int32_t largest = 0;
    for (const auto option : {USTRINGTRIE_BUILD_FAST, USTRINGTRIE_BUILD_SMALL}) {
        const auto* built = data.Build(option);
        largest = std::max(largest, data.built.length());
        int visited = 0;
        for (const auto& key : data.keys) {
            const std::int32_t extra = random() % 3 ? UnitFrom(random, alphabet) : static_cast<std::int32_t>(random() % 0x10000);
            Walk(built, key, random() % (key.size() + 1), extra);
            if (++visited == 300) break;
        }
        data.builder.clear();
        for (const auto& key : data.keys) {
            UErrorCode status = U_ZERO_ERROR;
            data.builder.add(icu::UnicodeString(key.data(), static_cast<std::int32_t>(key.size())), values == 1 ? 7 : static_cast<std::int32_t>(key.size() * 100000), status);
            Require(U_SUCCESS(status));
        }
    }
    return largest;
}

void TestAgainstIcu() {
    std::mt19937 random(68);
    for (int round = 0; round < 30; ++round) {
        Compare(random, 2 + round, 3 + round, 6, round % 4);
        Compare(random, 60, 65536, 3, round % 3);
        Compare(random, 12, 2, 40, 0);
    }
    Require(Compare(random, 20000, 65536, 6, 0) > 0xfc00);
}

void TestNumbers() {
    struct Delta {
        std::array<char16_t, 3> units;
        std::int32_t size;
        std::int32_t delta;
    };
    for (const auto& entry : {Delta{{0}, 1, 0}, Delta{{0xfbff}, 1, 0xfbff}, Delta{{0xfc00, 0xfc00}, 2, 0xfc00}, Delta{{0xfffe, 0xffff}, 2, 0x3feffff},
                              Delta{{0xffff, 0x03ff, 0x0000}, 3, 0x3ff0000}}) {
        const auto* start = entry.units.data();
        const auto end = reinterpret_cast<std::uintptr_t>(_ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(start));
        Require(end == reinterpret_cast<std::uintptr_t>(start) + (static_cast<std::uintptr_t>(entry.size) + entry.delta) * sizeof(char16_t));
    }
    const char16_t follow[] = {0x8102, 0x0304};
    struct Value {
        std::int32_t lead;
        std::int32_t value;
    };
    for (const auto& entry : {Value{0, 0}, Value{0x3fff, 0x3fff}, Value{0x4000, 0x8102}, Value{0x7ffe, 0x3ffe8102}, Value{0x7fff, static_cast<std::int32_t>(0x81020304u)}}) {
        Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(follow, entry.lead) == entry.value);
    }
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x40) == USTRINGTRIE_INTERMEDIATE_VALUE);
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x8000) == USTRINGTRIE_FINAL_VALUE);
}

void TestUniqueHalves() {
    Data data;
    for (char16_t key = u'a'; key <= u'f'; ++key) data.Add(std::u16string(1, key), key < u'd' ? 1 : 2);
    const auto* built = data.Build(USTRINGTRIE_BUILD_FAST);
    std::int32_t value = 0;
    std::int32_t expected = 0;
    Require(_ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(built, 0, &value) == 1 && value == 2);
    Require(icu::UCharsTrie(built).hasUniqueValue(expected) && expected == 2);
}

void TestObjects() {
    const char16_t units[] = {0x31, u'a', u'b', 0x8007};
    Icu::UCharsTrie trie{static_cast<char16_t*>(uprv_malloc_nid_postfix(8)), units, units + 1, 1};
    Require(liveAllocations == 1);
    Icu::UCharsTrie copy{};
    _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(&copy, &trie);
    Require(!copy.ownedArray && copy.units == units && copy.position == units + 1 && copy.remainingMatchLength == 1);
    Require(_ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(&copy, units, u'a') == USTRINGTRIE_NO_VALUE && copy.remainingMatchLength == 0);
    _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(&copy);
    Require(!copy.position && copy.remainingMatchLength == 0 && copy.units == units);
    Require(_ZN6icu_6810UCharsTrie4nextEi_nid_postfix(&copy, u'b') == USTRINGTRIE_NO_MATCH);
    const char16_t branch[] = {u'a', 0x8002, u'b', 0x8003};
    Require(_ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(&copy, branch, 1, u'b') == USTRINGTRIE_FINAL_VALUE && copy.position == branch + 3);
    std::int32_t value = 2;
    Require(_ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(branch, 2, 1, &value) == branch + 3 && value == 2);
    value = 3;
    Require(!_ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(branch, 2, 1, &value) && value == 3);
    Output output;
    _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(branch, 2, output.Guest());
    Require(output.text == u"ab" && output.reserved == 0);
    _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(&trie);
    _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(&copy);
    Require(liveAllocations == 0);

    const auto* unreadable = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    trie = {nullptr, unreadable, unreadable, -1};
    Require(Throws([&] { _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(&trie, u'a'); }) && trie.position == unreadable);
    Require(Throws([] { _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(nullptr); }));
    Require(Throws([&] { _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(unreadable); }));
    Require(Throws([&] { _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(&copy, nullptr, 0); }));
    trie = {nullptr, units, units, -1};
    Require(Throws([&] { _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(&trie, nullptr); }));
}

}

int main() {
    std::int32_t status = U_ZERO_ERROR;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == U_ZERO_ERROR);
    TestNumbers();
    TestObjects();
    TestUniqueHalves();
    TestAgainstIcu();
    return 0;
}
