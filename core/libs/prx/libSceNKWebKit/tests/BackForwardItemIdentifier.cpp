#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/HistoryItemExports.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>

namespace {

using NKWebKit::WebCoreAbi::BackForwardItemIdentifier;
using NKWebKit::WebCoreAbi::HistoryItem;
using NKWebKit::WebCoreAbi::LegacyBackForwardItemIdentifier;
using NKWebKit::WtfAbi::String;

using Predicate = bool (APS5_VABI*)(const LegacyBackForwardItemIdentifier*);
constexpr Predicate IsValid = _ZNK7WebCore25BackForwardItemIdentifier7isValidEv;
constexpr auto Deleted = UINT64_MAX;

static_assert(sizeof(LegacyBackForwardItemIdentifier) == 16);
static_assert(offsetof(LegacyBackForwardItemIdentifier, processIdentifier) == 0);
static_assert(offsetof(LegacyBackForwardItemIdentifier, itemIdentifier) == 8);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "BackForwardItemIdentifier check failed at line %u\n", location.line());
    std::abort();
}

void CheckWords() {
    constexpr LegacyBackForwardItemIdentifier invalid[]{{0, 0}, {Deleted, 0}, {Deleted, 1}, {Deleted, Deleted}};
    constexpr LegacyBackForwardItemIdentifier valid[]{
        {1, 0}, {0, 1}, {0, Deleted}, {1, Deleted}, {0xffffffffu, 7}, {1ULL << 32, 0}, {0, 1ULL << 32}, {Deleted - 1, 9}};
    for (auto sdk : {0x05000000u, 0x06000000u, 0x09000000u, 0u}) {
        ProgramSdkVersion::Set(sdk);
        for (const auto& test : invalid) Require(!IsValid(&test));
        for (const auto& test : valid) Require(IsValid(&test));
    }
}

void CheckHistoryItem() {
    const String empty;
    for (auto construct : {_ZN7WebCore11HistoryItemC1ERKN3WTF6StringES4_S4_NS_25BackForwardItemIdentifierE,
                           _ZN7WebCore11HistoryItemC2ERKN3WTF6StringES4_S4_NS_25BackForwardItemIdentifierE}) {
        for (const auto& words : {LegacyBackForwardItemIdentifier{Deleted, 7}, LegacyBackForwardItemIdentifier{7, Deleted}}) {
            HistoryItem item;
            construct(&item, &empty, &empty, &empty, std::bit_cast<BackForwardItemIdentifier>(words));
            Require(!std::memcmp(&item.identifier, &words, sizeof(words)));
            const auto stored = std::bit_cast<LegacyBackForwardItemIdentifier>(item.identifier);
            Require(IsValid(&stored) == (words.processIdentifier != Deleted));
        }
    }
}

void CheckGuestReads() {
    GuestPages pages;
    const std::uint64_t words[]{0, Deleted};
    auto* bytes = pages.LastBytes(sizeof(words));
    std::memcpy(bytes, words, sizeof(words));
    pages.MakeReadOnly();
    Require(IsValid(reinterpret_cast<const LegacyBackForwardItemIdentifier*>(bytes)));
    Require(!std::memcmp(bytes, words, sizeof(words)));
    Require(RefusesGuest([&] { IsValid(reinterpret_cast<const LegacyBackForwardItemIdentifier*>(pages.LastBytes(8))); }));
    Require(RefusesGuest([] { IsValid(nullptr); }));
}

}

int main() {
    CheckWords();
    CheckHistoryItem();
    CheckGuestReads();
    return 0;
}
