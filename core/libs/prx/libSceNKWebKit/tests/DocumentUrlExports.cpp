#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using WtfAbi::AtomString;
using WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Document URL check failed at line %u\n", static_cast<unsigned>(location.line()));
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

bool Is(const WtfAbi::StringImpl* string, std::string_view text) {
    return WtfAbi::EqualsLiteral(string, text);
}

Dom::Ref<Document> NewDocument(std::u16string text) {
    const OwnedUrl base;
    const String relative = WtfAbi::MakeString(std::move(text));
    OwnedUrl url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &base, &relative, nullptr);
    return Dom::CreateDocument(true, {}, url);
}

OwnedUrl Complete(const Document& document, const String& relative, bool isUtf8Forced = false) {
    return _ZNK7WebCore8Document11completeURLERKN3WTF6StringENS_22ScriptExecutionContext9ForceUTF8E(&document, &relative, isUtf8Forced);
}

void SetDocumentUri(Document& document, const String& uri) {
    _ZN7WebCore8Document14setDocumentURIERKN3WTF6StringE(&document, &uri);
}

void TestCompleteUrl() {
    const auto document = NewDocument(u"http://example.com/a/b?q");
    Require(Is(Complete(*document, WtfAbi::MakeString(u"c")).impl, "http://example.com/a/c"));
    Require(Is(Complete(*document, WtfAbi::MakeString(u"")).impl, "http://example.com/a/b?q"));
    const OwnedUrl none = Complete(*document, String());
    Require(!none.impl);

    int decoder = 0;
    DefaultWeakPtrImpl frame{1, &decoder};
    document->decoder = &decoder;
    Require(Is(Complete(*document, WtfAbi::MakeString(u"/d"), true).impl, "http://example.com/d"));
    RequireThrows<std::runtime_error>([&] { Complete(*document, WtfAbi::MakeString(u"/d")); });
    document->decoder = nullptr;
    document->frame = &frame;
    RequireThrows<std::runtime_error>([&] { Complete(*document, WtfAbi::MakeString(u"/d")); });
    frame.ptr = nullptr;
    Require(Is(Complete(*document, WtfAbi::MakeString(u"/d")).impl, "http://example.com/d"));
    document->frame = nullptr;
}

Dom::Ref<Document> NewPage(std::u16string text, std::u16string_view encoding, const Dom::OriginSettings& settings = {}) {
    const auto url = NewDocument(std::move(text));
    const Dom::ParserEnvironment environment{true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(encoding), settings}};
    return Dom::CreateDocument(true, environment, url->url);
}

struct QueryCase {
    std::u16string_view relative;
    std::string_view inWindows1252;
    std::string_view inUtf8;
};

void TestQueryOfAPage() {
    constexpr QueryCase Cases[] = {
        {u"/x?\u00e9", "https://a.example/x?%E9", "https://a.example/x?%C3%A9"},
        {u"x?\u00e9#\u00e9", "https://a.example/dir/x?%E9#%C3%A9", "https://a.example/dir/x?%C3%A9#%C3%A9"},
        {u"\u00e9", "https://a.example/dir/%C3%A9", "https://a.example/dir/%C3%A9"},
        {u"?\u20ac\u0152\u017e~", "https://a.example/dir/p.html?%80%8C%9E~", "https://a.example/dir/p.html?%E2%82%AC%C5%92%C5%BE~"},
        {u"?a=\u4e2d&b", "https://a.example/dir/p.html?a=%26%2320013%3B&b", "https://a.example/dir/p.html?a=%E4%B8%AD&b"},
        {u"?\U0001f600", "https://a.example/dir/p.html?%26%23128512%3B", "https://a.example/dir/p.html?%F0%9F%98%80"},
        {u"?\x80\x81\x9f\u00a0\u00ff", "https://a.example/dir/p.html?%26%23128%3B%81%26%23159%3B%A0%FF", "https://a.example/dir/p.html?%C2%80%C2%81%C2%9F%C2%A0%C3%BF"},
        {u"foo:x?\u00e9", "foo:x?%C3%A9", "foo:x?%C3%A9"},
    };
    const auto latin1 = NewPage(u"https://a.example/dir/p.html", u"windows-1252");
    const auto utf8 = NewPage(u"https://a.example/dir/p.html", u"UTF-8");
    const auto utf16 = NewPage(u"https://a.example/dir/p.html", u"UTF-16LE");
    for (const QueryCase& test : Cases) {
        const String relative = WtfAbi::MakeString(test.relative);
        Require(Is(Complete(*latin1, relative).impl, test.inWindows1252) && Is(Complete(*latin1, relative, true).impl, test.inUtf8));
        Require(Is(Complete(*utf8, relative).impl, test.inUtf8) && Is(Complete(*utf16, relative).impl, test.inUtf8));
    }
}

void TestDocumentUri() {
    const auto document = NewDocument(u"http://example.com/a/b");
    SetDocumentUri(*document, WtfAbi::MakeString(u"https://uri.example/x/y"));
    Require(Is(document->documentURI.impl, "https://uri.example/x/y") && Is(document->baseURL.impl, "https://uri.example/x/y"));
    Require(Is(document->url.impl, "http://example.com/a/b"));
    Require(Is(Complete(*document, WtfAbi::MakeString(u"z")).impl, "https://uri.example/x/z"));
    SetDocumentUri(*document, WtfAbi::MakeString(u"not a url"));
    Require(Is(document->documentURI.impl, "not a url") && !document->baseURL.impl);
    SetDocumentUri(*document, WtfAbi::MakeString(u"https://uri.example/x/y"));
    SetDocumentUri(*document, WtfAbi::MakeString(u""));
    Require(Is(document->documentURI.impl, "") && !document->baseURL.impl);
}

std::string CompleteOn(std::u16string_view page, std::u16string_view documentUrl = u"http://host/dir/page.html") {
    const auto document = NewDocument(std::u16string(documentUrl));
    Html::DocumentParser parser(*document);
    parser.Append(page);
    parser.Finish();
    const OwnedUrl url = Complete(*document, WtfAbi::MakeString(u"a?b"));
    const auto view = WtfAbi::ViewOf(url.impl);
    std::string text;
    for (unsigned index = 0; index < view.length; ++index) text += static_cast<char>(WtfAbi::CodeUnitAt(view, index));
    return text;
}

struct BaseCase {
    std::u16string_view page;
    std::string_view expected;
};

void TestBaseElement() {
    constexpr BaseCase Cases[] = {
        {u"<p>x", "http://host/dir/a?b"},
        {u"<base href=http://other/a/><p>x", "http://other/a/a?b"},
        {u"<base href='sub/'><base href='two/'>", "http://host/dir/sub/a?b"},
        {u"<base><base href='two/'>", "http://host/dir/two/a?b"},
        {u"<base href=' \n sub/ '>", "http://host/dir/sub/a?b"},
        {u"<base href=''><base href='two/'>", "http://host/dir/a?b"},
        {u"<base target=_top>", "http://host/dir/a?b"},
        {u"<base href='data:text/plain,x'>", "http://host/dir/a?b"},
        {u"<base href='javascript:1'>", "http://host/dir/a?b"},
        {u"<template><base href=http://t/></template>", "http://host/dir/a?b"},
        {u"<svg><title><base href=http://late/></title></svg>", "http://late/a?b"},
        {u"<body><p><base href=http://late/>", "http://late/a?b"},
        {u"<table><base href=http://foster/>", "http://foster/a?b"},
        {u"<meta http-equiv=content-security-policy content=\"base-uri 'none'\"><p>", "http://host/dir/a?b"},
        {u"<base href=http://first/><meta http-equiv=content-security-policy content=\"base-uri 'none'\"><base href=http://second/>", "http://first/a?b"},
        {u"<meta http-equiv=Content-Security-Policy content=\"base-uri 'none'\"><base href=http://x/>", "http://host/dir/a?b"},
        {u"<meta http-equiv=content-security-policy content='base-uri http://second'><base href=http://first/><base href=http://second/>", "http://host/dir/a?b"},
        {u"<meta http-equiv=content-security-policy content='base-uri http://second'><base href=http://second/>", "http://second/a?b"},
        {u"<body><meta http-equiv=content-security-policy content=\"base-uri 'none'\"><base href=http://late/>", "http://late/a?b"},
    };
    for (const BaseCase& test : Cases) {
        const std::string url = CompleteOn(test.page);
        if (url == test.expected) continue;
        std::fprintf(stderr, "completeURL gives %s, expected %.*s\n", url.c_str(), static_cast<int>(test.expected.size()), test.expected.data());
        std::abort();
    }
    Require(CompleteOn(u"<base href='x/'>", u"about:blank") == "a?b");

    const auto document = NewDocument(u"http://host/dir/page.html");
    Html::DocumentParser parser(*document);
    parser.Append(u"<base target=_top><base href='sub/' target=_self><b></b>");
    parser.Finish();
    Require(Is(document->baseTarget.impl, "_top") && Is(document->baseURL.impl, "http://host/dir/sub/"));
    SetDocumentUri(*document, WtfAbi::MakeString(u"http://elsewhere/"));
    Require(Is(document->baseURL.impl, "http://host/dir/sub/"));
    Element& second = *Dom::NextElementSibling(*Dom::FirstElementChild(*Dom::HeadOf(*document)));
    Dom::ParserRemoveChild(*second.parentNode, second);
    Require(Is(document->baseURL.impl, "http://elsewhere/") && !document->baseElementURL.impl && Is(document->baseTarget.impl, "_top"));
}

void TestOrigin() {
    const auto reference = NewDocument(u"http://example.com/");
    Document* document = reference.Get();
    Require(Is(_ZNK7WebCore8Document6domainEv(document).impl, ""));
    const String first = _ZNK7WebCore8Document29originIdentifierForPasteboardEv(document);
    const String second = _ZNK7WebCore8Document29originIdentifierForPasteboardEv(document);
    Require(first.impl == second.impl && first.impl == document->uniqueIdentifier.impl);
    const auto view = WtfAbi::ViewOf(first.impl);
    Require(view.length == 41 && WtfAbi::CodeUnitAt(view, 4) == ':' && WtfAbi::CodeUnitAt(view, 13) == '-' && WtfAbi::CodeUnitAt(view, 19) == '4' && WtfAbi::CodeUnitAt(view, 28) == '-');
    Require(std::string_view("89ab").find(static_cast<char>(WtfAbi::CodeUnitAt(view, 24))) != std::string_view::npos);
    const auto other = NewDocument(u"");
    Require(!WtfAbi::EqualStrings(_ZNK7WebCore8Document29originIdentifierForPasteboardEv(other.Get()).impl, first.impl));

    SecurityOriginPolicy* policy = document->context.securityOriginPolicy;
    auto origin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&document->url);
    std::swap(policy->securityOrigin, origin.m_ptr);
    Require(Is(_ZNK7WebCore8Document6domainEv(document).impl, "example.com"));
    Require(Is(_ZNK7WebCore8Document29originIdentifierForPasteboardEv(document).impl, "http://example.com"));
    std::swap(policy->securityOrigin, origin.m_ptr);
}

void TestOriginOfAPage() {
    const auto page = NewPage(u"https://a.example:8443/dir/p.html", u"UTF-8");
    Require(Is(_ZNK7WebCore8Document6domainEv(page.Get()).impl, "a.example"));
    Require(Is(_ZNK7WebCore8Document29originIdentifierForPasteboardEv(page.Get()).impl, "https://a.example:8443") && !page->uniqueIdentifier.impl);

    const auto file = NewPage(u"file:///app0/x.html", u"UTF-8");
    const String identifier = _ZNK7WebCore8Document29originIdentifierForPasteboardEv(file.Get());
    Require(Is(_ZNK7WebCore8Document6domainEv(file.Get()).impl, "") && WtfAbi::ViewOf(identifier.impl).length == 41 && identifier.impl == file->uniqueIdentifier.impl);
    const auto openFile = NewPage(u"file:///app0/x.html", u"UTF-8", {.allowsFileAccessFromFiles = true});
    Require(Is(_ZNK7WebCore8Document29originIdentifierForPasteboardEv(openFile.Get()).impl, "file://"));

    const auto blob = NewPage(u"blob:https://a.example/1", u"UTF-8");
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document6domainEv(blob.Get()); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document29originIdentifierForPasteboardEv(blob.Get()); });
    Require(Is(Complete(*blob, WtfAbi::MakeString(u"https://b.example/x")).impl, "https://b.example/x"));
}

}

int main() {
    TestCompleteUrl();
    TestQueryOfAPage();
    TestDocumentUri();
    TestBaseElement();
    TestOrigin();
    TestOriginOfAPage();
    std::puts("Document URL tests passed");
    return 0;
}
