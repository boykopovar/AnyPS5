#include "prx/libSceNKWebKit/include/TextEncodingExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;
using WebCore::EncodedBytes;
using WebCore::TextEncoding;

static_assert(sizeof(TextEncoding) == 24 && alignof(TextEncoding) == 8);
static_assert(offsetof(TextEncoding, vtable) == 0 && offsetof(TextEncoding, name) == 8);
static_assert(offsetof(TextEncoding, backslashAsCurrencySymbol) == 16);
static_assert(sizeof(EncodedBytes) == 16 && offsetof(EncodedBytes, buffer) == 0);
static_assert(offsetof(EncodedBytes, capacity) == 8 && offsetof(EncodedBytes, size) == 12);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "TextEncoding check failed at line %u\n", location.line());
    std::abort();
}

template<typename Error, typename Action>
void Reject(Action action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    Require(false, location);
}

WebCore::EncodeForURLParsing Slot(const TextEncoding& encoding) {
    return reinterpret_cast<WebCore::EncodeForURLParsing>(const_cast<void*>(encoding.vtable[0]));
}

void CheckBytes(const TextEncoding& encoding, StringView view, unsigned capacity, std::initializer_list<std::uint8_t> expected,
                std::source_location location = std::source_location::current()) {
    std::uint8_t sentinel = 0;
    EncodedBytes result{&sentinel, 1, 1};
    Require(Slot(encoding)(&result, &encoding, view) == &result, location);
    Require(result.size == expected.size() && result.capacity == capacity, location);
    if (!result.size) {
        Require(!result.buffer, location);
        return;
    }
    Require(result.buffer && result.buffer != &sentinel && result.buffer != view.data, location);
    Require(std::memcmp(result.buffer, expected.begin(), result.size) == 0, location);
    _ZN3WTF8fastFreeEPv(result.buffer);
}

void CheckURL(const TextEncoding* encoding, std::u16string_view source, std::string_view expected,
              std::source_location location = std::source_location::current()) {
    const String input = _ZN3WTF10StringImpl6createEPKDsj(source.data(), static_cast<unsigned>(source.size()));
    const unsigned references = input.impl->refCount;
    const URL base{};
    URL result{};
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&result, &base, &input, encoding);
    const String owner(result.impl);
    Require((result.bits & 1) && owner.impl && (owner.impl->hashAndFlags & 4), location);
    Require(input.impl->refCount == references && owner.impl != input.impl, location);
    Require(std::string_view(static_cast<const char*>(owner.impl->data), owner.impl->length) == expected, location);
    Require(result.queryEnd == expected.substr(0, expected.find('#')).size(), location);
}

}

int main() {
    ProgramSdkVersion::Set(0);
    const auto* utf8 = _ZN7WebCore12UTF8EncodingEv();
    const auto* latin = _ZN7WebCore21WindowsLatin1EncodingEv();
    Require(utf8 && latin && utf8 != latin);
    Require(utf8->name && std::strcmp(utf8->name, "UTF-8") == 0 && !latin->name);
    Require(utf8->backslashAsCurrencySymbol == u'\\' && latin->backslashAsCurrencySymbol == u'\\');
    Require(utf8->vtable && utf8->vtable == latin->vtable && utf8->vtable[0] && utf8->vtable[1] && utf8->vtable[2]);
    std::thread([&] {
        Require(_ZN7WebCore12UTF8EncodingEv() == utf8 && _ZN7WebCore21WindowsLatin1EncodingEv() == latin);
    }).join();

    const auto* unreadable = reinterpret_cast<const void*>(std::numeric_limits<std::uintptr_t>::max());
    const std::uint8_t narrow[]{0, 0xe9};
    const char16_t isolated[]{0xd800, u'A', 0xdc00};
    const TextEncoding copy = *utf8;
    CheckBytes(copy, {narrow, 2, true}, 6, {0, 0xc3, 0xa9});
    CheckBytes(*utf8, {u"\U0001F600", 2, false}, 6, {0xf0, 0x9f, 0x98, 0x80});
    CheckBytes(*utf8, {isolated, 3, false}, 9, {0xed, 0xa0, 0x80, 0x41, 0xed, 0xb0, 0x80});
    CheckBytes(*utf8, {unreadable, 0, false}, 0, {});
    CheckBytes(*latin, {unreadable, 1, true}, 0, {});

    const auto encode = Slot(*utf8);
    EncodedBytes result{};
    Reject<std::invalid_argument>([&] { encode(nullptr, utf8, {narrow, 2, true}); });
    Reject<std::invalid_argument>([&] { encode(&result, nullptr, {}); });
    Reject<std::invalid_argument>([&] { encode(&result, utf8, {unreadable, 1, false}); });
    Reject<std::length_error>([&] { encode(&result, utf8, {narrow, std::numeric_limits<unsigned>::max() / 3 + 1, true}); });

    for (const auto sdk : {0u, 0x01000000u, 0x05000000u, 0x06000000u, 0x09000000u}) {
        ProgramSdkVersion::Set(sdk);
        Require(_ZN7WebCore12UTF8EncodingEv() == utf8 && _ZN7WebCore21WindowsLatin1EncodingEv() == latin);
        const StringView decomposed{u"e\u0301", 2, false};
        const bool normalize = sdk == 0x01000000u || sdk == 0x05000000u;
        if (normalize)
            CheckBytes(*utf8, decomposed, 3, {0xc3, 0xa9});
        else
            CheckBytes(*utf8, decomposed, 6, {0x65, 0xcc, 0x81});
        CheckURL(utf8, u"https://h/?e\u0301#f", normalize ? "https://h/?%C3%A9#f" : "https://h/?e%CC%81#f");
        const std::u16string source = u"https://h/?" + std::u16string(300, u'x') + u"e\u0301#f";
        const std::string expected = "https://h/?" + std::string(300, 'x') + (normalize ? "%C3%A9#f" : "e%CC%81#f");
        CheckURL(&copy, source, expected);
        CheckURL(latin, u"https://h/?\u00e9#f", "https://h/?#f");
        CheckURL(utf8, u"https://h/?\u00e9", "https://h/?%C3%A9");
        CheckURL(latin, u"https://h/?\u00e9", "https://h/?");
    }
}
