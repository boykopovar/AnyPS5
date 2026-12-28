#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::ElementName;
using Dom::Ref;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::String;
using WtfAbi::StringImpl;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Document element check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

template <typename TException, typename TFunction>
void RequireThrows(TFunction function, std::source_location location = std::source_location::current()) {
    try {
        function();
    } catch (const TException&) {
        return;
    }
    Require(false, location);
}

bool Is(const String& string, std::string_view text) {
    return WtfAbi::EqualsLiteral(string.impl, text);
}

Ref<Document> Parse(std::u16string_view text, const Dom::ParserEnvironment& environment = {true, false}, std::u16string_view address = u"http://host/dir/page.html") {
    const WtfAbi::URL none{};
    const String addressText = WtfAbi::MakeString(address);
    OwnedUrl url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &none, &addressText, nullptr);
    return Html::ParseDocument(text, environment, url);
}

Dom::ParserEnvironment PageWithEncoding(std::u16string_view encoding) {
    return {true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(encoding), {}}};
}

Element* ById(const Document& document, std::string_view id) {
    const AtomString atom{WtfAbi::AtomFrom(id)};
    Element* element = _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
    Require(element != nullptr);
    return element;
}

Ref<Element> CreateWithoutValue(Document& document, ElementName element, NodeName attribute) {
    const auto created = Dom::CreateElement(document, Markup::NameForNode(element));
    const Dom::NewAttribute attributes[] = {{Markup::NameForNode(attribute), String()}};
    Dom::ParserSetAttributes(*created, attributes);
    return created;
}

void TestAnchorAddresses() {
    struct Case {
        std::u16string_view attribute;
        std::string_view address;
        bool isValid;
        std::string_view origin;
    };
    constexpr Case cases[] = {
        {u"href=' x?q#f '", "http://host/dir/x?q#f", true, "http://host"},
        {u"href", "http://host/dir/page.html", true, "http://host"},
        {u"href='#top'", "http://host/dir/page.html#top", true, "http://host"},
        {u"href=//other", "http://other/", true, "http://other"},
        {u"href=https://other:443/a", "https://other/a", true, "https://other"},
        {u"href=https://OTHER:8443/a", "https://other:8443/a", true, "https://other:8443"},
        {u"href=https://user:word@other/", "https://user:word@other/", true, "https://other"},
        {u"href=mailto:a@b", "mailto:a@b", true, "null"},
        {u"href=data:,x", "data:,x", true, "null"},
        {u"href=file:///app0/x", "file:///app0/x", true, "file://"},
        {u"href=' http://[x '", " http://[x ", false, "null"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<a id=a ").append(test.attribute).append(u"></a><map><area id=area ").append(test.attribute).append(u"></map>"));
        for (const char* id : {"a", "area"}) {
            const Element* anchor = ById(*document, id);
            const OwnedUrl url = _ZNK7WebCore17HTMLAnchorElement4hrefEv(anchor);
            Require(WtfAbi::EqualsLiteral(url.impl, test.address) && Dom::IsValid(url) == test.isValid);
            Require(Is(_ZNK7WebCore17HTMLAnchorElement6originEv(anchor), test.origin));
        }
    }

    const auto document = Parse(u"<a id=none name=x></a><a id=blob href=blob:https://a.example/1></a>");
    const Element* none = ById(*document, "none");
    const auto withoutValue = CreateWithoutValue(*document, ElementName::HTML_a, NodeName::hrefAttr);
    for (const Element* anchor : {none, static_cast<const Element*>(withoutValue.Get())}) {
        const OwnedUrl url = _ZNK7WebCore17HTMLAnchorElement4hrefEv(anchor);
        Require(!url.impl && !Dom::IsValid(url) && Is(_ZNK7WebCore17HTMLAnchorElement6originEv(anchor), "null"));
    }
    const Element* blob = ById(*document, "blob");
    Require(WtfAbi::EqualsLiteral(_ZNK7WebCore17HTMLAnchorElement4hrefEv(blob).impl, "blob:https://a.example/1"));
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore17HTMLAnchorElement6originEv(blob); });
}

void TestAnchorText() {
    const auto document = Parse(u"<a id=a>x<b>y<!--z--></b>\n<br>\u4e2d<template>no</template></a><a id=empty><!--z--></a>");
    const String text = _ZN7WebCore17HTMLAnchorElement4textEv(ById(*document, "a"));
    Require(Dom::UnitsOf(text.impl) == u"xy\n\u4e2d");
    Require(Is(_ZN7WebCore17HTMLAnchorElement4textEv(ById(*document, "empty")), ""));
}

String BaseAddressOf(const Element* base) {
    return _ZNK7WebCore15HTMLBaseElement4hrefEv(base);
}

void TestBaseAddress() {
    struct Case {
        std::u16string_view attribute;
        std::string_view address;
    };
    constexpr Case cases[] = {
        {u"", "http://host/dir/page.html"},
        {u"href", "http://host/dir/page.html"},
        {u"href=' /p '", "http://host/p"},
        {u"href='sub/'", "http://host/dir/sub/"},
        {u"href=data:,x", "data:,x"},
        {u"href=' http://[x '", " http://[x "},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<base href=http://first/a/><base id=base ").append(test.attribute).append(u">"));
        Require(Is(BaseAddressOf(ById(*document, "base")), test.address));
    }

    const auto document = Parse(u"<base id=base href=sub/><base id=none><a id=a href=x>");
    const Element* base = ById(*document, "base");
    const auto setUri = [&](std::u16string_view text) {
        const String uri = WtfAbi::MakeString(text);
        _ZN7WebCore8Document14setDocumentURIERKN3WTF6StringE(document.Get(), &uri);
    };
    setUri(u"https://uri/x/y");
    Require(Is(BaseAddressOf(base), "https://uri/x/sub/") && WtfAbi::EqualsLiteral(_ZNK7WebCore17HTMLAnchorElement4hrefEv(ById(*document, "a")).impl, "http://host/dir/sub/x"));
    setUri(u"");
    Require(Is(BaseAddressOf(base), "sub/") && BaseAddressOf(base).impl == Dom::AttributeValue(*base, NodeName::hrefAttr));
    Require(Is(BaseAddressOf(ById(*document, "none")), ""));
    setUri(u"https://uri/x/y");
    Require(Is(BaseAddressOf(CreateWithoutValue(*document, ElementName::HTML_base, NodeName::hrefAttr).Get()), "https://uri/x/y"));
}

void TestAddressesOfAPage() {
    constexpr std::u16string_view text = u"<base id=base href='/base/?\u00e4'><a id=a href='x?\u00e4'>";
    const auto latin1 = Parse(text, PageWithEncoding(u"windows-1252"));
    const auto utf8 = Parse(text, PageWithEncoding(u"UTF-8"));
    Require(Is(BaseAddressOf(ById(*latin1, "base")), "http://host/base/?%E4") && Is(BaseAddressOf(ById(*utf8, "base")), "http://host/base/?%C3%A4"));
    Require(WtfAbi::EqualsLiteral(_ZNK7WebCore17HTMLAnchorElement4hrefEv(ById(*latin1, "a")).impl, "http://host/base/x?%E4"));
    Require(WtfAbi::EqualsLiteral(_ZNK7WebCore17HTMLAnchorElement4hrefEv(ById(*utf8, "a")).impl, "http://host/base/x?%C3%A4"));

    const auto blank = Parse(u"<base id=base href=x><base id=full href=http://other/><a id=a href=x>", PageWithEncoding(u"UTF-8"), u"about:blank");
    Require(Is(BaseAddressOf(ById(*blank, "base")), "x") && Is(BaseAddressOf(ById(*blank, "full")), "http://other/"));
    const OwnedUrl address = _ZNK7WebCore17HTMLAnchorElement4hrefEv(ById(*blank, "a"));
    Require(WtfAbi::EqualsLiteral(address.impl, "x") && !Dom::IsValid(address));

    const auto restricted = Parse(u"<meta http-equiv=content-security-policy content=\"base-uri 'none'\"><base id=base href=/other/><a id=a href=x>");
    Require(Is(BaseAddressOf(ById(*restricted, "base")), "http://host/other/"));
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore17HTMLAnchorElement4hrefEv(ById(*restricted, "a")); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore17HTMLAnchorElement6originEv(ById(*restricted, "a")); });

    int object = 0;
    DefaultWeakPtrImpl frame{1, &object};
    utf8->frame = &frame;
    RequireThrows<std::runtime_error>([&] { BaseAddressOf(ById(*utf8, "base")); });
    utf8->frame = nullptr;
    utf8->decoder = &object;
    RequireThrows<std::runtime_error>([&] { BaseAddressOf(ById(*utf8, "base")); });
    utf8->decoder = nullptr;
}

template <typename TException>
void RequireAllStop(const Element* element) {
    RequireThrows<TException>([&] { _ZNK7WebCore17HTMLAnchorElement4hrefEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore17HTMLAnchorElement6originEv(element); });
    RequireThrows<TException>([&] { _ZN7WebCore17HTMLAnchorElement4textEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore15HTMLBaseElement4hrefEv(element); });
}

void TestStops() {
    RequireAllStop<std::invalid_argument>(nullptr);
    RequireAllStop<std::invalid_argument>(reinterpret_cast<const Element*>(std::uintptr_t{8}));
    const auto document = Parse(u"<a id=a href=x>text</a>");
    const Element* anchor = ById(*document, "a");
    for (const std::uint32_t version : {1u, 0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        RequireAllStop<std::runtime_error>(anchor);
    }
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(Is(_ZN7WebCore17HTMLAnchorElement4textEv(anchor), "text"));
    }
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        TestAnchorAddresses();
        TestAnchorText();
        TestBaseAddress();
        TestAddressesOfAPage();
        TestStops();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("document element tests passed");
    return 0;
}
