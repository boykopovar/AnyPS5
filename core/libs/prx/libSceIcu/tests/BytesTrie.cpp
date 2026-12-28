#include "prx/libSceIcu/BytesTrie.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/bytestream.h"
#include "unicode/bytestrie.h"
#include "unicode/bytestriebuilder.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <random>
#include <set>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "ICU BytesTrie check failed at line %u\n", location.line());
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

using Append = void (APS5_VABI*)(Icu::LocaleByteSink*, const char*, std::int32_t);

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size);

constexpr std::array<Append, 3> Vtable = {nullptr, nullptr, AppendBytes};

struct Sink {
    const Append* vtable = Vtable.data();
    std::string bytes;

    Icu::LocaleByteSink* Guest() { return reinterpret_cast<Icu::LocaleByteSink*>(this); }
};

void APS5_VABI AppendBytes(Icu::LocaleByteSink* sink, const char* data, std::int32_t size) {
    reinterpret_cast<Sink*>(sink)->bytes.append(data, static_cast<std::size_t>(size));
}

struct Pair {
    explicit Pair(const icu::StringPiece& data) : native(data.data()) { _ZN6icu_689BytesTrieC1EPKv_nid_postfix(&guest, data.data()); }

    Pair(const Pair& other) : native(other.native) { _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(&guest, &other.guest); }

    void Check(std::int32_t result, std::int32_t expected, std::source_location location = std::source_location::current()) {
        Require(result == expected, location);
        Require(_ZNK6icu_689BytesTrie7currentEv_nid_postfix(&guest) == native.current(), location);
        if (expected == USTRINGTRIE_NO_MATCH) {
            Require(!guest.position, location);
            return;
        }
        Require(_ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(&guest) == native.getState64(), location);
        if (USTRINGTRIE_HAS_VALUE(expected)) {
            Require(_ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(guest.position + 1, *guest.position >> 1) == native.getValue(), location);
        }
        std::int32_t value = 0x55555555;
        std::int32_t expectedValue = 0x55555555;
        const auto unique = _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(guest.position + guest.remainingMatchLength + 1, 0, &value);
        Require((unique != 0) == (native.hasUniqueValue(expectedValue) != 0) && value == expectedValue, location);
        Sink sink;
        std::string bytes;
        icu::StringByteSink<std::string> nativeSink(&bytes);
        const auto count = _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(&guest, sink.Guest());
        Require(count == native.getNextBytes(nativeSink) && sink.bytes == bytes, location);
    }

    Icu::BytesTrie guest;
    icu::BytesTrie native;
};

struct Data {
    explicit Data(UErrorCode status = U_ZERO_ERROR) : builder(status) { Require(U_SUCCESS(status)); }

    void Add(const std::string& key, std::int32_t value) {
        if (!keys.insert(key).second) return;
        UErrorCode status = U_ZERO_ERROR;
        builder.add(key, value, status);
        Require(U_SUCCESS(status));
    }

    icu::StringPiece Build(UStringTrieBuildOption option) {
        UErrorCode status = U_ZERO_ERROR;
        const auto data = builder.buildStringPiece(option, status);
        Require(U_SUCCESS(status));
        return data;
    }

    icu::BytesTrieBuilder builder;
    std::set<std::string> keys;
};

void Walk(const icu::StringPiece& data, const std::string& key, std::size_t split, std::int32_t extra) {
    Pair bytes(data);
    for (std::size_t index = 0; index < key.size(); ++index) {
        const auto byte = index % 2 ? static_cast<std::int32_t>(static_cast<signed char>(key[index])) : static_cast<std::int32_t>(static_cast<std::uint8_t>(key[index]));
        Pair miss(bytes);
        miss.Check(_ZN6icu_689BytesTrie4nextEi_nid_postfix(&miss.guest, extra), miss.native.next(extra));
        if (index == 0) bytes.Check(_ZN6icu_689BytesTrie5firstEi_nid_postfix(&bytes.guest, byte), bytes.native.first(byte));
        else bytes.Check(_ZN6icu_689BytesTrie4nextEi_nid_postfix(&bytes.guest, byte), bytes.native.next(byte));
    }
    const auto past = _ZN6icu_689BytesTrie4nextEi_nid_postfix(&bytes.guest, extra);
    bytes.Check(past, bytes.native.next(extra));

    Pair text(data);
    const auto head = static_cast<std::int32_t>(split);
    const auto result = _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(&text.guest, key.data(), head);
    text.Check(result, text.native.next(key.data(), head));
    if (text.guest.position) {
        const auto state = text.native.getState64();
        Pair resumed(data);
        Require(_ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(&resumed.guest, state) == &resumed.guest);
        resumed.native.resetToState64(state);
        resumed.Check(_ZN6icu_689BytesTrie4nextEPKci_nid_postfix(&resumed.guest, key.c_str() + split, -1), resumed.native.next(key.c_str() + split, -1));
    }
    Pair longer(data);
    const auto extended = key + static_cast<char>(extra & 0x7f);
    const auto length = static_cast<std::int32_t>(extended.size());
    longer.Check(_ZN6icu_689BytesTrie4nextEPKci_nid_postfix(&longer.guest, extended.data(), length), longer.native.next(extended.data(), length));
}

void Compare(std::mt19937& random, int count, int alphabet, int longest, int values) {
    Data data;
    data.Add("", static_cast<std::int32_t>(random()));
    while (static_cast<int>(data.keys.size()) < count) {
        std::string key(1 + random() % longest, '\0');
        for (auto& byte : key) byte = static_cast<char>((alphabet > 127 ? 0 : 'a') + random() % alphabet);
        data.Add(key, values == 0 ? static_cast<std::int32_t>(random()) >> (random() % 32) : static_cast<std::int32_t>(random() % values));
    }
    for (const auto option : {USTRINGTRIE_BUILD_FAST, USTRINGTRIE_BUILD_SMALL}) {
        const auto built = data.Build(option);
        int visited = 0;
        for (const auto& key : data.keys) {
            Walk(built, key, random() % (key.size() + 1), static_cast<std::int32_t>(random() % 256));
            if (++visited == 400) break;
        }
        data.builder.clear();
        for (const auto& key : data.keys) {
            UErrorCode status = U_ZERO_ERROR;
            data.builder.add(key, values == 1 ? 7 : static_cast<std::int32_t>(key.size() * 1000), status);
            Require(U_SUCCESS(status));
        }
    }
}

void TestAgainstIcu() {
    std::mt19937 random(68);
    for (int round = 0; round < 40; ++round) {
        Compare(random, 2 + round, 3 + round, 6, round % 4);
        Compare(random, 60, 256, 3, round % 3);
        Compare(random, 12, 2, 30, 0);
    }
    Compare(random, 9000, 256, 4, 0);
}

void TestUniqueHalves() {
    Data data;
    for (char key = 'a'; key <= 'f'; ++key) data.Add(std::string(1, key), key < 'd' ? 1 : 2);
    const auto built = data.Build(USTRINGTRIE_BUILD_FAST);
    std::int32_t value = 0;
    Require(_ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(reinterpret_cast<const std::uint8_t*>(built.data()), 0, &value) == 1 && value == 2);
    std::int32_t expected = 0;
    Require(icu::BytesTrie(built.data()).hasUniqueValue(expected) && expected == 2);
}

void TestDeltas() {
    struct Case {
        std::array<std::uint8_t, 5> bytes;
        std::int32_t size;
        std::int32_t delta;
    };
    constexpr Case cases[] = {
        {{0x00}, 1, 0}, {{0xbf}, 1, 0xbf}, {{0xc0, 0xc0}, 2, 0xc0}, {{0xef, 0xff}, 2, 0x2fff}, {{0xf0, 0x30, 0x00}, 3, 0x3000},
        {{0xfd, 0xff, 0xff}, 3, 0xdffff}, {{0xfe, 0x0e, 0x00, 0x00}, 4, 0xe0000}, {{0xff, 0x01, 0x02, 0x03, 0x04}, 5, 0x1020304}};
    for (const auto& entry : cases) {
        const auto* start = entry.bytes.data();
        Require(_ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(start) == start + entry.size);
        const auto end = reinterpret_cast<std::uintptr_t>(_ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(start));
        Require(end == reinterpret_cast<std::uintptr_t>(start) + static_cast<std::uintptr_t>(entry.size + entry.delta));
    }
    const std::uint8_t follow[] = {0x81, 0x02, 0x03, 0x04};
    struct Value {
        std::int32_t lead;
        std::int32_t skipped;
        std::int32_t value;
    };
    for (const auto& entry : {Value{0x10, 0, 0}, Value{0x50, 0, 0x40}, Value{0x51, 1, 0x81}, Value{0x6b, 1, 0x1a81}, Value{0x6c, 2, 0x8102},
                              Value{0x7d, 2, 0x118102}, Value{0x7e, 3, 0x810203}, Value{0x7f, 4, static_cast<std::int32_t>(0x81020304u)}}) {
        Require(_ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(follow, entry.lead) == entry.value);
        for (const std::int32_t final : {0, 1})
            Require(_ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(follow, entry.lead << 1 | final) == follow + entry.skipped);
    }
}

void TestObjects() {
    const std::uint8_t bytes[] = {0x11, 'a', 0xe9, 0x25};
    Icu::BytesTrie trie;
    auto* owned = uprv_malloc_nid_postfix(8);
    _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(&trie, owned, bytes);
    Require(liveAllocations == 1 && trie.ownedArray == owned && trie.bytes == bytes && trie.position == bytes && trie.remainingMatchLength == -1);
    Icu::BytesTrie copy;
    _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(&copy, &trie);
    Require(!copy.ownedArray && copy.bytes == bytes && copy.position == bytes && copy.remainingMatchLength == -1);
    const char accented[] = {'a', static_cast<char>(0xe9)};
    Require(_ZN6icu_689BytesTrie4nextEPKci_nid_postfix(&copy, accented, 2) == USTRINGTRIE_NO_MATCH && !copy.position);
    Require(_ZN6icu_689BytesTrie4nextEi_nid_postfix(&copy, 'a') == USTRINGTRIE_NO_MATCH);
    Require(_ZN6icu_689BytesTrie5firstEi_nid_postfix(&copy, 'a') == USTRINGTRIE_NO_VALUE);
    Require(_ZN6icu_689BytesTrie4nextEi_nid_postfix(&copy, static_cast<signed char>(0xe9)) == USTRINGTRIE_FINAL_VALUE);
    Require(_ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(&copy, bytes, 'b') == USTRINGTRIE_NO_MATCH);
    _ZN6icu_689BytesTrie5firstEi_nid_postfix(&copy, 'a');
    _ZN6icu_689BytesTrie4stopEv_nid_postfix(&copy);
    Require(!copy.position && copy.remainingMatchLength == 0);
    const std::uint8_t branch[] = {'a', 0x25, 'b', 0x27};
    Require(_ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(&copy, branch, 1, 'b') == USTRINGTRIE_FINAL_VALUE && copy.position == branch + 3);
    std::int32_t value = 2;
    Require(_ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(branch, 2, 1, &value) == branch + 3 && value == 2);
    value = 3;
    Require(!_ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(branch, 2, 1, &value) && value == 3);
    Sink sink;
    _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(branch, 2, sink.Guest());
    _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(sink.Guest(), 0x163);
    Require(sink.bytes == "abc");
    _ZN6icu_689BytesTrieD1Ev_nid_postfix(&trie);
    _ZN6icu_689BytesTrieD2Ev_nid_postfix(&copy);
    Require(liveAllocations == 0);

    Icu::BytesTrieIterator source{bytes, bytes + 1, bytes + 2, 3, 4, &trie, 5, 6, &copy};
    Icu::BytesTrieIterator target{};
    Require(_ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(&target, &source) == &target);
    Require(target.bytes == bytes && target.position == bytes + 1 && target.initialPosition == bytes + 2 && target.remainingMatchLength == 3);
    Require(target.initialRemainingMatchLength == 4 && target.string == &trie && target.maximumLength == 5 && target.value == 6 && target.stack == &copy);

    auto* unreadable = reinterpret_cast<const std::uint8_t*>(std::uintptr_t{0x10});
    Require(Throws([] { _ZNK6icu_689BytesTrie7currentEv_nid_postfix(nullptr); }));
    Require(Throws([&] { _ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(unreadable); }));
    _ZN6icu_689BytesTrieC1EPKv_nid_postfix(&trie, unreadable);
    Require(Throws([&] { _ZN6icu_689BytesTrie5firstEi_nid_postfix(&trie, 'a'); }) && trie.position == unreadable);
}

}

int main() {
    std::int32_t status = U_ZERO_ERROR;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == U_ZERO_ERROR);
    TestDeltas();
    TestObjects();
    TestUniqueHalves();
    TestAgainstIcu();
    return 0;
}
