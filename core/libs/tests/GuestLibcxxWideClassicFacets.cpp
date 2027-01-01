#include "GuardedBuffer.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using GuestLocale::LibcxxFacet;

constexpr std::uint64_t Digit = 0x0400;
constexpr std::uint64_t Lower = 0x1000;
constexpr std::uint64_t Space = 0x4000;
constexpr std::uint64_t Upper = 0x8000;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %u\n", location.line());
    std::abort();
}

template <typename TError, typename TAction>
void RequireThrows(TAction&& action, std::source_location location = std::source_location::current()) {
    bool thrown = false;
    try {
        action();
    } catch (const TError&) {
        thrown = true;
    }
    Require(thrown, location);
}

struct CtypeVtable {
    GuestLocale::LibcxxFacetVtable base;
    bool (APS5_VABI *is)(const LibcxxFacet*, std::uint64_t, char16_t);
    const char16_t* (APS5_VABI *isRange)(const LibcxxFacet*, const char16_t*, const char16_t*, std::uint64_t*);
    const char16_t* (APS5_VABI *scanIs)(const LibcxxFacet*, std::uint64_t, const char16_t*, const char16_t*);
    const char16_t* (APS5_VABI *scanNot)(const LibcxxFacet*, std::uint64_t, const char16_t*, const char16_t*);
    char16_t (APS5_VABI *toUpper)(const LibcxxFacet*, char16_t);
    const char16_t* (APS5_VABI *toUpperRange)(const LibcxxFacet*, char16_t*, const char16_t*);
    char16_t (APS5_VABI *toLower)(const LibcxxFacet*, char16_t);
    const char16_t* (APS5_VABI *toLowerRange)(const LibcxxFacet*, char16_t*, const char16_t*);
    char16_t (APS5_VABI *widen)(const LibcxxFacet*, char);
    const char* (APS5_VABI *widenRange)(const LibcxxFacet*, const char*, const char*, char16_t*);
    char (APS5_VABI *narrow)(const LibcxxFacet*, char16_t, char);
    const char16_t* (APS5_VABI *narrowRange)(const LibcxxFacet*, const char16_t*, const char16_t*, char, char*);
};

struct CollateVtable {
    GuestLocale::LibcxxFacetVtable base;
    int (APS5_VABI *compare)(const LibcxxFacet*, const char16_t*, const char16_t*, const char16_t*, const char16_t*);
    void* (APS5_VABI *transform)(void*, const LibcxxFacet*, const char16_t*, const char16_t*);
    std::int64_t (APS5_VABI *hash)(const LibcxxFacet*, const char16_t*, const char16_t*);
};

template <typename TVtable>
const TVtable& Methods(const LibcxxFacet* facet) {
    return *reinterpret_cast<const TVtable*>(facet->vtable);
}

LibcxxFacet* ClassicFacet(GuestLocale::LibcxxLocaleId& id, const char* name) {
    const auto* const classic = _ZNSt3__16locale7classicEv_nid_postfix();
    Require(_ZNKSt3__16locale9has_facetERNS0_2idE_nid_postfix(classic, &id));
    auto* const facet = _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(classic, &id);
    Require(facet == _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(classic, &id));
    Require(std::strcmp(reinterpret_cast<const LibcException::TypeRecord* const*>(facet->vtable)[-1]->name, name) == 0);
    RequireThrows<std::invalid_argument>([&] { facet->vtable->deleteObject(facet); });
    return facet;
}

void TestCtypeCharacters() {
    const auto* const facet = ClassicFacet(_ZNSt3__15ctypeIwE2idE_nid_postfix, "NSt3__15ctypeIwEE");
    const auto& methods = Methods<CtypeVtable>(facet);
    const auto* const narrow = _ZNKSt3__16locale9use_facetERNS0_2idE_nid_postfix(_ZNSt3__16locale7classicEv_nid_postfix(), &_ZNSt3__15ctypeIcE2idE_nid_postfix);
    const auto* const table = *reinterpret_cast<const std::uint64_t* const*>(narrow + 1);
    for (std::uint32_t code = 0; code <= 0xffff; ++code) {
        const auto character = static_cast<char16_t>(code);
        const bool ascii = code < 0x80;
        std::uint64_t mask = 0xa5;
        Require(methods.isRange(facet, &character, &character + 1, &mask) == &character + 1 && mask == (ascii ? table[code] : 0));
        Require(methods.is(facet, Digit, character) == (code >= '0' && code <= '9'));
        Require(methods.is(facet, Upper, character) == (code >= 'A' && code <= 'Z'));
        Require(methods.is(facet, Lower, character) == (code >= 'a' && code <= 'z'));
        Require(methods.toUpper(facet, character) == (code >= 'a' && code <= 'z' ? code - 32 : code));
        Require(methods.toLower(facet, character) == (code >= 'A' && code <= 'Z' ? code + 32 : code));
        Require(methods.narrow(facet, character, '?') == (ascii ? static_cast<char>(code) : '?'));
    }
    Require(!methods.is(facet, 0, u'a') && methods.is(facet, Digit | Space, u' '));
    Require(methods.widen(facet, 'a') == u'a' && methods.widen(facet, '\x80') == 0xff80 && methods.widen(facet, '\xff') == 0xffff);
}

void TestCtypeRanges() {
    const auto* const facet = ClassicFacet(_ZNSt3__15ctypeIwE2idE_nid_postfix, "NSt3__15ctypeIwEE");
    const auto& methods = Methods<CtypeVtable>(facet);
    std::u16string text = u"  aB9\u0431Z";
    const auto* const first = text.data();
    const auto* const last = first + text.size();
    Require(methods.scanNot(facet, Space, first, last) == first + 2);
    Require(methods.scanIs(facet, Digit, first, last) == first + 4);
    Require(methods.scanIs(facet, Upper, first + 4, last) == first + 6);
    Require(methods.scanNot(facet, Lower | Upper | Digit, first + 2, last) == first + 5);
    Require(methods.scanIs(facet, Digit, first, first + 4) == first + 4 && methods.scanNot(facet, Space, first, first + 2) == first + 2);
    Require(methods.scanIs(facet, 0, first, last) == last && methods.scanNot(facet, 0, first, last) == first);
    Require(methods.scanIs(facet, Digit, nullptr, nullptr) == nullptr);

    Require(methods.toUpperRange(facet, text.data() + 1, last) == last && text == u"  AB9\u0431Z");
    Require(methods.toLowerRange(facet, text.data(), last - 1) == last - 1 && text == u"  ab9\u0431Z");

    std::array<char, 8> narrow;
    narrow.fill('.');
    Require(methods.narrowRange(facet, first, last, '?', narrow.data()) == last);
    Require(std::string_view(narrow.data(), narrow.size()) == "  ab9?Z.");
    const std::string bytes = "a\x7f\x80\xff";
    std::array<char16_t, 5> wide;
    wide.fill(u'.');
    Require(methods.widenRange(facet, bytes.data(), bytes.data() + bytes.size(), wide.data()) == bytes.data() + bytes.size());
    Require(wide == std::array<char16_t, 5>{u'a', 0x7f, 0xff80, 0xffff, u'.'});

    RequireThrows<std::invalid_argument>([&] { methods.scanIs(facet, Digit, last, first); });
    RequireThrows<std::invalid_argument>([&] { methods.toUpperRange(facet, text.data() + 1, first); });
    RequireThrows<std::invalid_argument>([&] { methods.scanIs(facet, Digit, first, reinterpret_cast<const char16_t*>(reinterpret_cast<const char*>(first) + 1)); });
    GuardedBuffer guarded;
    auto* const character = guarded.At<char16_t>(1);
    *character = u'1';
    Require(methods.scanIs(facet, Digit, character, character + 2) == character);
    RequireThrows<std::invalid_argument>([&] { methods.scanNot(facet, Digit, character, character + 2); });
}

int Compare(std::u16string_view left, std::u16string_view right) {
    const auto* const facet = ClassicFacet(_ZNSt3__17collateIwE2idE_nid_postfix, "NSt3__17collateIwEE");
    return Methods<CollateVtable>(facet).compare(facet, left.data(), left.data() + left.size(), right.data(), right.data() + right.size());
}

std::uint64_t Hash(std::u16string_view text) {
    const auto* const facet = ClassicFacet(_ZNSt3__17collateIwE2idE_nid_postfix, "NSt3__17collateIwEE");
    return static_cast<std::uint64_t>(Methods<CollateVtable>(facet).hash(facet, text.data(), text.data() + text.size()));
}

void TestCollate() {
    Require(Compare(u"", u"") == 0 && Compare(u"abc", u"abc") == 0);
    Require(Compare(u"ab", u"abc") == -1 && Compare(u"abc", u"ab") == 1);
    Require(Compare(u"a", u"\u0431") == -1 && Compare(u"\uffff", u"a") == 1);
    Require(Hash(u"") == 0 && Hash(u"a") == 0x61 && Hash(u"ab") == 0x672 && Hash(u"\uffff") == 0xffff);
    Require(Hash(u"abcdefghijklmnopqrstuvwxyz") == 0x3431f131712ef2a);

    const auto* const facet = ClassicFacet(_ZNSt3__17collateIwE2idE_nid_postfix, "NSt3__17collateIwEE");
    const auto& methods = Methods<CollateVtable>(facet);
    std::u16string text = u"0123456789";
    std::array<char16_t, 12> shortResult;
    shortResult.fill(0xa5a5);
    Require(methods.transform(shortResult.data(), facet, text.data(), text.data() + text.size()) == shortResult.data());
    Require(static_cast<unsigned char>(shortResult[0]) == 20 && std::u16string_view(shortResult.data() + 1) == text);

    for (const std::size_t size : {11u, 15u, 16u, 5000u}) {
        text.assign(size, u'\u0431');
        text.back() = u'z';
        std::array<std::uint64_t, 3> longResult{};
        methods.transform(longResult.data(), facet, text.data(), text.data() + text.size());
        auto* const data = reinterpret_cast<char16_t*>(longResult[2]);
        Require(longResult[0] == ((size + 8) / 8 * 8 | 1) && longResult[1] == size && std::u16string_view(data) == text);
        _ZdlPv_nid_postfix(data);
        Require(Compare(text, text) == 0 && Compare(text, text.substr(1)) == 1);
    }
    RequireThrows<std::invalid_argument>([&] { methods.hash(facet, text.data() + 1, text.data()); });
    RequireThrows<std::invalid_argument>([&] { methods.compare(facet, nullptr, text.data(), text.data(), text.data()); });
}

}

int main() {
    ApplicationHeapInitialize_nid_no_patch(ApplicationEmptyProcessParameters_nid_no_patch());
    TestCtypeCharacters();
    TestCtypeRanges();
    TestCollate();
    std::puts("libc++ classic wide facet tests passed");
    return 0;
}
