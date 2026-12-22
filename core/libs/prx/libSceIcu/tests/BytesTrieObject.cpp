#include "prx/libSceIcu/BytesTrieObject.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU BytesTrie check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireRejected(TCall call, std::source_location location = std::source_location::current()) {
    errno = 77;
    try {
        call();
    } catch (const std::invalid_argument&) {
        Require(errno == 77, location);
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

void Construction() {
    const std::uint8_t data[4]{};
    std::uint8_t owned = 0;
    Icu::BytesTrieObject trie{&owned, nullptr, nullptr, 9};
    _ZN6icu_689BytesTrieC1EPKv_nid_postfix(&trie, data);
    Require(!trie.ownedArray && trie.bytes == data && trie.pos == data && trie.remainingMatchLength == -1);
    _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(&trie, &owned, data);
    Require(trie.ownedArray == &owned && trie.bytes == data && trie.pos == data && trie.remainingMatchLength == -1);
    trie.pos = data + 3;
    trie.remainingMatchLength = 5;
    Icu::BytesTrieObject copy{&owned, nullptr, nullptr, 0};
    _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(&copy, &trie);
    Require(!copy.ownedArray && copy.bytes == data && copy.pos == data + 3 && copy.remainingMatchLength == 5);
}

void State() {
    const std::uint8_t data[64]{};
    for (std::int32_t remaining = -1; remaining <= 14; ++remaining) {
        for (std::uint64_t offset = 0; offset < sizeof(data); ++offset) {
            Icu::BytesTrieObject trie{nullptr, data, data + offset, remaining};
            const std::uint64_t state = _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(&trie);
            Require(state == ((static_cast<std::uint64_t>(remaining + 2) << 59) | offset));
            trie.pos = nullptr;
            trie.remainingMatchLength = 99;
            Require(_ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(&trie, state) == &trie);
            Require(trie.bytes == data && trie.pos == data + offset && trie.remainingMatchLength == remaining);
        }
    }
    Icu::BytesTrieObject trie{nullptr, data, data + 2, 4};
    _ZN6icu_689BytesTrie4stopEv_nid_postfix(&trie);
    Require(trie.bytes == data && !trie.pos && trie.remainingMatchLength == 4);
}

void Skipping() {
    const std::uint8_t data[8]{};
    const struct {
        std::int32_t lead;
        std::ptrdiff_t skipped;
    } values[] = {{0x20, 0}, {0xa1, 0}, {0xa2, 1}, {0xd7, 1}, {0xd8, 2}, {0xfb, 2}, {0xfc, 3}, {0xfd, 3}, {0xfe, 4}, {0xff, 4}};
    for (const auto& value : values) Require(_ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(data, value.lead) - data == value.skipped);

    const struct {
        std::uint8_t lead;
        std::ptrdiff_t skipped;
    } deltas[] = {{0x00, 1}, {0xbf, 1}, {0xc0, 2}, {0xef, 2}, {0xf0, 3}, {0xfd, 3}, {0xfe, 4}, {0xff, 5}};
    for (const auto& delta : deltas) Require(_ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(&delta.lead) - &delta.lead == delta.skipped);
}

void Unreadable() {
    Icu::BytesTrieObject trie{};
    RequireRejected([] { _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Unmapped<Icu::BytesTrieObject>(), nullptr); });
    RequireRejected([&] { _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(&trie, Unmapped<Icu::BytesTrieObject>()); });
    RequireRejected([] { _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(nullptr); });
    RequireRejected([] { _ZN6icu_689BytesTrie4stopEv_nid_postfix(Unmapped<Icu::BytesTrieObject>()); });
    RequireRejected([] { _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(Unmapped<std::uint8_t>()); });
}

}

int main() {
    Construction();
    State();
    Skipping();
    Unreadable();
}
