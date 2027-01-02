#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include "prx/libSceNKWebKit/src/DomDocument.hpp"

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;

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

    const auto document = Parse(u"<a id=none name=x></a><a id=blob href=blob:https://a.example/1></a>", PageWithEncoding(u"UTF-8"));
    Require(Is(_ZNK7WebCore14SecurityOrigin8toStringEv(&Dom::SecurityOriginOf(*document)), "http://host"));
    const Element* none = ById(*document, "none");
    const auto withoutValue = CreateWith(*document, ElementName::HTML_a, NodeName::hrefAttr, String());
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
    Require(Is(BaseAddressOf(CreateWith(*document, ElementName::HTML_base, NodeName::hrefAttr, String()).Get()), "https://uri/x/y"));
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

    const auto restricted = Parse(u"<meta http-equiv=content-security-policy content=\"base-uri 'self'\"><base id=base href=http://host/other/><a id=a href=x>", PageWithEncoding(u"UTF-8"), u"blob:http://host/1");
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

void TestCrossOrigin() {
    struct Case {
        std::u16string_view attribute;
        const char* setting;
    };
    constexpr Case cases[] = {
        {u"", nullptr},
        {u"crossorigin", "anonymous"},
        {u"crossorigin=anonymous", "anonymous"},
        {u"crossorigin=Use-Credentials", "use-credentials"},
        {u"crossorigin=' use-credentials'", "anonymous"},
        {u"crossorigin=use-credentialsx", "anonymous"},
        {u"crossorigin=use&#13;credentials", "anonymous"},
        {u"crossorigin=use-credential", "anonymous"},
        {u"crossorigin=u\u017fe-credentials", "anonymous"},
        {u"crossorigin=use&#13;credentials", "anonymous"},
        {u"cross-origin=use-credentials", nullptr},
    };
    const auto isSetting = [](const String& string, const char* setting) { return setting ? Is(string, setting) : !string.impl; };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<link id=link ").append(test.attribute).append(u"><script id=script type=x ").append(test.attribute).append(u"></script>"));
        Require(isSetting(_ZNK7WebCore15HTMLLinkElement11crossOriginEv(ById(*document, "link")), test.setting));
        Require(isSetting(_ZNK7WebCore17HTMLScriptElement11crossOriginEv(ById(*document, "script")), test.setting));
    }
    const auto document = Parse(u"");
    Require(!_ZNK7WebCore15HTMLLinkElement11crossOriginEv(CreateWith(*document, ElementName::HTML_link, NodeName::crossoriginAttr, String()).Get()).impl);
    const String credentials = WtfAbi::MakeString(u"use-credentials");
    Require(Is(_ZNK7WebCore15HTMLLinkElement11crossOriginEv(CreateWith(*document, ElementName::HTML_link, NodeName::crossoriginAttr, credentials).Get()), "use-credentials"));
    Require(Is(_ZNK7WebCore17HTMLScriptElement11crossOriginEv(CreateWith(*document, ElementName::HTML_script, NodeName::crossoriginAttr, credentials).Get()), "use-credentials"));
}

void TestRelation() {
    const auto document = Parse(u"<link id=a rel=' Next  prev '><link id=empty rel><link id=none rev=next>");
    const Element* link = ById(*document, "a");
    const AtomString* relation = _ZNK7WebCore15HTMLLinkElement3relEv(link);
    Require(Is(relation->string, " Next  prev ") && relation->string.impl == Dom::AttributeValue(*link, NodeName::relAttr));
    Require(relation == _ZNK7WebCore15HTMLLinkElement3relEv(link));
    Require(Is(_ZNK7WebCore15HTMLLinkElement3relEv(ById(*document, "empty"))->string, ""));
    Require(!_ZNK7WebCore15HTMLLinkElement3relEv(ById(*document, "none"))->string.impl);
}

void TestTitleText() {
    const auto document = Parse(u"<title id=a> a&amp;<b>\u4e2d </title><title id=empty></title>");
    Require(Dom::UnitsOf(_ZNK7WebCore16HTMLTitleElement4textEv(ById(*document, "a")).impl) == u" a&<b>\u4e2d ");
    Require(Is(_ZNK7WebCore16HTMLTitleElement4textEv(ById(*document, "empty")), ""));

    const auto title = Create(*document, ElementName::HTML_title);
    const auto inner = Create(*document, ElementName::HTML_b);
    Dom::ParserAppendChild(*inner, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"inner")));
    const auto nested = Create(*document, ElementName::HTML_title);
    Dom::ParserAppendChild(*nested, *inner);
    Require(Is(_ZNK7WebCore16HTMLTitleElement4textEv(nested.Get()), ""));
    Dom::ParserRemoveChild(*nested, *inner);

    Dom::ParserAppendChild(*title, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"one ")));
    Dom::ParserAppendChild(*title, *inner);
    Dom::ParserAppendChild(*title, *Dom::CreateComment(*document, WtfAbi::MakeString(u"comment")));
    Dom::ParserAppendChild(*title, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"two")));
    Require(Is(_ZNK7WebCore16HTMLTitleElement4textEv(title.Get()), "one two"));
}

void TestStops() {
    const auto document = Parse(u"<a id=a href=x>text</a>");
    RequireStops(ById(*document, "a"),
        _ZNK7WebCore17HTMLAnchorElement4hrefEv, _ZNK7WebCore17HTMLAnchorElement6originEv,
        _ZN7WebCore17HTMLAnchorElement4textEv, _ZNK7WebCore15HTMLBaseElement4hrefEv,
        _ZNK7WebCore15HTMLLinkElement3relEv, _ZNK7WebCore15HTMLLinkElement11crossOriginEv,
        _ZNK7WebCore17HTMLScriptElement11crossOriginEv, _ZNK7WebCore16HTMLTitleElement4textEv);
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(Is(_ZN7WebCore17HTMLAnchorElement4textEv(ById(*document, "a")), "text"));
    }
}

}

int main() {
    return RunTests([] {
        TestAnchorAddresses();
        TestAnchorText();
        TestBaseAddress();
        TestAddressesOfAPage();
        TestCrossOrigin();
        TestRelation();
        TestTitleText();
        TestStops();
    });
}
