#include "prx/libSceIcu/UCharsTrieObject.hpp"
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
    std::fprintf(stderr, "ICU UCharsTrie check failed at line %u\n", location.line());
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
    const char16_t data[4]{};
    char16_t owned = 0;
    const Icu::UCharsTrieObject trie{&owned, data, data + 3, 5};
    for (const auto construct : {_ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix, _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix}) {
        Icu::UCharsTrieObject copy{&owned, nullptr, nullptr, 0};
        construct(&copy, &trie);
        Require(!copy.ownedArray && copy.uchars == data && copy.pos == data + 3 && copy.remainingMatchLength == 5);
    }
}

void State() {
    const char16_t data[64]{};
    for (std::int32_t remaining = -1; remaining <= 14; ++remaining) {
        for (std::uint64_t offset = 0; offset < 64; ++offset) {
            Icu::UCharsTrieObject trie{nullptr, data, nullptr, 99};
            const std::uint64_t state = (static_cast<std::uint64_t>(remaining + 2) << 59) | offset;
            Require(_ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(&trie, state) == &trie);
            Require(trie.uchars == data && trie.pos == data + offset && trie.remainingMatchLength == remaining);
        }
    }
    Icu::UCharsTrieObject trie{nullptr, data, data + 2, 4};
    _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(&trie);
    Require(trie.uchars == data && !trie.pos && trie.remainingMatchLength == 4);
}

void Values() {
    const char16_t units[] = {0x1234, 0xabcd};
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(nullptr, 0) == 0);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(nullptr, 0x3fff) == 0x3fff);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(units, 0x4000) == 0x1234);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(units, 0x7ffe) == 0x3ffe1234);
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(units, 0x7fff) == 0x1234abcd);
    const char16_t negative[] = {0xffff, 0xfffe};
    Require(_ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(negative, 0x7fff) == -2);
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x7fff) == 3);
    Require(_ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(0x8000) == 2);
}

void Jumps() {
    static const char16_t data[0x10010] = {0xfbff};
    Require(_ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(data) == data + 1 + 0xfbff);
    const char16_t twoUnits[] = {0xfc00, 7, 0, 0, 0, 0, 0, 0, 0, 0};
    Require(_ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(twoUnits) == twoUnits + 2 + 7);
    const char16_t threeUnits[] = {0xffff, 0, 3, 0, 0, 0, 0};
    Require(_ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(threeUnits) == threeUnits + 3 + 3);
}

void Unreadable() {
    Icu::UCharsTrieObject trie{};
    RequireRejected([&] { _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(&trie, Unmapped<Icu::UCharsTrieObject>()); });
    RequireRejected([] { _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(nullptr, 0); });
    RequireRejected([] { _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Unmapped<Icu::UCharsTrieObject>()); });
    RequireRejected([] { _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(Unmapped<char16_t>(), 0x7fff); });
    RequireRejected([] { _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(Unmapped<char16_t>()); });
}

}

int main() {
    Construction();
    State();
    Values();
    Jumps();
    Unreadable();
    const char iterator[128]{};
    Require(_ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(iterator) == iterator + 40);
}
