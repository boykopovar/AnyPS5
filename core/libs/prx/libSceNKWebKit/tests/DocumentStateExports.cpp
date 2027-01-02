#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using WtfAbi::AtomString;
using WtfAbi::String;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Document state check failed at line %u\n", static_cast<unsigned>(location.line()));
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

bool Is(const AtomString* atom, std::string_view text) {
    return WtfAbi::EqualsLiteral(atom->string.impl, text);
}

Dom::Ref<Document> Parse(std::u16string_view text) {
    return Html::ParseDocument(text, false);
}

void TestFlags() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    Require(_ZNK7WebCore8Document11topDocumentEv(document) == document);
    Require(!_ZNK7WebCore8Document20isRunningUserScriptsEv(document));
    _ZN7WebCore8Document23setAsRunningUserScriptsEv(document);
    Require(document->isRunningUserScripts && _ZNK7WebCore8Document20isRunningUserScriptsEv(document));

    _ZN7WebCore8Document24setShouldCreateRenderersEb(document, false);
    Require(!document->createRenderers);
    _ZN7WebCore8Document24setShouldCreateRenderersEb(document, true);
    Require(document->createRenderers);

    document->styleRecalcCount = 5;
    Require(_ZNK7WebCore8Document16styleRecalcCountEv(document) == 5);
    _ZN7WebCore8Document25startTrackingStyleRecalcsEv(document);
    Require(!_ZNK7WebCore8Document16styleRecalcCountEv(document));

    _ZN7WebCore8Document28setNeedsDOMWindowResizeEventEv(document);
    Require(document->needsDOMWindowResizeEvent);
    Require(!_ZNK7WebCore8Document22wheelEventHandlerCountEv(document));
}

void TestStyleRecalcCountInEveryProgram() {
    constexpr std::size_t size = 0xae0 + sizeof(std::uint32_t);
    alignas(8) std::array<std::byte, size> bytes{};
    const auto countAt = [&](std::uint32_t sdkVersion, std::size_t offset) {
        ProgramSdkVersion::Set(sdkVersion);
        bytes.fill(std::byte{0xff});
        const std::uint32_t count = 7;
        std::memcpy(bytes.data() + offset, &count, sizeof(count));
        return _ZNK7WebCore8Document16styleRecalcCountEv(reinterpret_cast<const Document*>(bytes.data())) == count;
    };
    for (const std::uint32_t sdkVersion : {0x03200001u, 0x05ffffffu}) Require(countAt(sdkVersion, 0x7fc));
    for (const std::uint32_t sdkVersion : {0u, 0x06000000u, 0x08ffffffu}) Require(countAt(sdkVersion, 0x898));
    for (const std::uint32_t sdkVersion : {0x09000000u, 0x13400000u}) Require(countAt(sdkVersion, 0xae0));
    for (const std::uint32_t sdkVersion : {0x03200001u, 0x09000000u, 0x06000000u}) {
        ProgramSdkVersion::Set(sdkVersion);
        RequireThrows<std::invalid_argument>([] { _ZNK7WebCore8Document16styleRecalcCountEv(nullptr); });
    }
}

void TestWheelHandlers() {
    for (const std::u16string_view text : {u"<p onwheel=a>", u"<p OnMouseWheel>", u"<svg onwheel=a>", u"<body><body onwheel=a>", u"<x-y onwheel=a>"})
        RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document22wheelEventHandlerCountEv(Parse(text).Get()); });
    for (const std::u16string_view text : {u"<p onclick=a>", u"<math onwheel=a>", u"<template><p onwheel=a></template>"})
        Require(!_ZNK7WebCore8Document22wheelEventHandlerCountEv(Parse(text).Get()));
    const auto document = Parse(u"");
    auto* const targets = std::exchange(document->wheelEventTargets, reinterpret_cast<decltype(document->wheelEventTargets)>(document.Get()));
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document22wheelEventHandlerCountEv(document.Get()); });
    document->wheelEventTargets = targets;
}

void TestViewport() {
    const auto document = Parse(u"");
    WebCore::ViewportArguments613 arguments = _ZNK7WebCore8Document17viewportArgumentsEv(document.Get());
    Require(arguments.width == -1 && arguments.maxZoom == -1);
    document->viewportArguments.width = 320;
    arguments = _ZNK7WebCore8Document17viewportArgumentsEv(document.Get());
    Require(arguments.width == 320 && arguments.height == -1);
}

WebCore::ViewportArguments613 ViewportOf(std::u16string_view text) {
    return _ZNK7WebCore8Document17viewportArgumentsEv(Parse(text).Get());
}

void TestViewportMeta() {
    using WebCore::ViewportArguments613;
    const ViewportArguments613 parsed = ViewportOf(u"<meta name=ViewPort content=' width = 320 ,,initial-scale=2\n user-scalable=no,viewport-fit=cover'>");
    Require(parsed.type == ViewportArguments613::ViewportMeta && parsed.width == 320 && parsed.widthWasExplicit && parsed.zoom == 2);
    Require(parsed.userZoom == 0 && parsed.viewportFit == WebCore::ViewportFit613::Cover && parsed.height == -1);
    Require(ViewportOf(u"<meta name=viewport content='width=2;height=3'>").height == -1);
    Require(ViewportOf(u"<meta name=viewport content='width 5=6'>").width == 6);
    Require(ViewportOf(u"<meta name=viewport content='width=,height=7'>").height == 7);
    const ViewportArguments613 withoutValue = ViewportOf(u"<meta name=viewport content='width,height=300'>");
    Require(withoutValue.width == 0 && withoutValue.height == 300);
    Require(ViewportOf(u"<meta name=viewport content='width=device-width'>").width == ViewportArguments613::ValueDeviceWidth);
    Require(ViewportOf(u"<meta name=viewport content=''>").type == ViewportArguments613::ViewportMeta);

    const ViewportArguments613 last = ViewportOf(u"<meta name=viewport content='width=1,height=2'><p><meta name=viewport content='width=3'>");
    Require(last.width == 3 && last.height == -1);
    for (const std::u16string_view text : {u"<meta name=viewport>", u"<meta name=viewports content='width=1'>", u"<template><meta name=viewport content='width=1'></template>",
             u"<p name=viewport content='width=1'>"})
        Require(ViewportOf(text).type == ViewportArguments613::Implicit && ViewportOf(text).width == -1);
}

void TestViewportMetaInEveryProgram() {
    for (const std::uint32_t version : {0x03200001u, 0x09000000u, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        const auto document = Parse(u"<meta name=viewport content='width=320,viewport-fit=cover'>");
        const auto& arguments = document->viewportArguments;
        Require(arguments.width == 320 && arguments.widthWasExplicit && arguments.viewportFit == WebCore::ViewportFit613::Cover);
    }
}

void TestViewportResultInEveryProgram() {
    using WebCore::ViewportArguments613;
    constexpr unsigned char Guard = 0xa5;
    const auto document = Parse(u"<meta name=viewport content='width=320'>");
    const auto read = reinterpret_cast<void* (APS5_VABI*)(void*, const Document*)>(_ZNK7WebCore8Document17viewportArgumentsEv);
    std::array<unsigned char, sizeof(ViewportArguments613) + 16> result;
    const auto isGuardedFrom = [&](std::size_t start) { return std::all_of(result.begin() + start, result.end(), [](unsigned char byte) { return byte == Guard; }); };

    result.fill(Guard);
    read(result.data(), document.Get());
    ViewportArguments613 arguments;
    std::memcpy(&arguments, result.data(), sizeof(arguments));
    Require(arguments.width == 320 && arguments.widthWasExplicit && isGuardedFrom(sizeof(arguments)));

    for (const std::uint32_t version : {0x03200001u, 0x09000000u}) {
        result.fill(Guard);
        ProgramSdkVersion::Set(version);
        RequireThrows<std::runtime_error>([&] { read(result.data(), document.Get()); });
        ProgramSdkVersion::Set(0x06000000u);
        Require(isGuardedFrom(0));
    }
}

void TestViewportKeptByInsertion() {
    using WebCore::ViewportArguments613;
    const auto document = Parse(u"<meta name=viewport content='width=1'>");
    const auto meta = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_meta));
    const Dom::NewAttribute attributes[] = {
        {Markup::NameForNode(Dom::NodeName::nameAttr), WtfAbi::AtomFrom("viewport")}, {Markup::NameForNode(Dom::NodeName::contentAttr), WtfAbi::AtomFrom("width=2")}};
    Dom::ParserSetAttributes(*meta, attributes);
    const auto fragment = Dom::CreateDocumentFragment(*document);
    Dom::ParserAppendChild(*fragment, *meta);
    Require(document->viewportArguments.width == 1);
    Dom::ParserRemoveChild(*fragment, *meta);
    document->viewportArguments.type = ViewportArguments613::CSSDeviceAdaptation;
    Dom::ParserAppendChild(*Dom::BodyOf(*document), *meta);
    Require(document->viewportArguments.width == 1);
    Dom::ParserRemoveChild(*Dom::BodyOf(*document), *meta);
    document->viewportArguments.type = ViewportArguments613::ViewportMeta;
    Dom::ParserAppendChild(*Dom::BodyOf(*document), *meta);
    Require(document->viewportArguments.width == 2);
}

void TestStorageAccess() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    const RegistrableDomain none{};
    const RegistrableDomain empty{WtfAbi::MakeString(u"")};
    const RegistrableDomain first{WtfAbi::MakeString(u"a.example")};
    const RegistrableDomain second{WtfAbi::MakeString(u"b.example")};
    const auto has = _ZN7WebCore8Document56hasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE;
    const auto set = _ZN7WebCore8Document59setHasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE;
    Require(has(document, &none) && !has(document, &empty) && !has(document, &first));
    set(document, &first);
    Require(has(document, &first) && !has(document, &second) && !has(document, &none));
    set(document, &second);
    Require(has(document, &second) && !has(document, &first));
}

void TestXml() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    const String current = WtfAbi::MakeString(u"1.0");
    const String newer = WtfAbi::MakeString(u"1.1");
    const String none;
    {
        const auto refused = _ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE(document, &newer);
        Require(!refused.hasValue && static_cast<std::uint8_t>(refused.exception.code) == 6 && !refused.exception.message);
        Require(!_ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE(document, &none).hasValue && !document->xmlVersion.impl);
        Require(_ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE(document, &current).hasValue && document->xmlVersion.impl == current.impl);
    }

    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "text/html"));
    _ZN7WebCore8Document16setXMLStandaloneEb(document, true);
    Require(document->xmlStandalone == XmlStandalone::Standalone && Is(_ZNK7WebCore8Document11contentTypeEv(document), "text/xml"));
    _ZN7WebCore8Document16setXMLStandaloneEb(document, false);
    Require(document->xmlStandalone == XmlStandalone::NotStandalone && Is(_ZNK7WebCore8Document11contentTypeEv(document), "text/html"));
    _ZN7WebCore8Document16setXMLStandaloneEb(document, true);
    document->documentClasses = DocumentClassXHTML | DocumentClassHTML;
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "application/xhtml+xml"));
    document->documentClasses = DocumentClassSVG;
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "image/svg+xml"));
    _ZN7WebCore8Document16setXMLStandaloneEb(document, false);
    document->documentClasses = 0;
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "application/xml"));
    document->overriddenMIMEType = WtfAbi::MakeString(u"a/b");
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "a/b"));
}

void TestText() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    Require(Is(_ZNK7WebCore8Document10designModeEv(document), "off"));
    document->designMode = DesignMode::On;
    Require(Is(_ZNK7WebCore8Document10designModeEv(document), "on"));
    document->designMode = DesignMode::Off;
    Require(Is(_ZNK7WebCore8Document10designModeEv(document), "off"));
    document->designMode = DesignMode::Inherit;

    const String charset = WtfAbi::MakeString(u"shift_jis");
    _ZN7WebCore8Document10setCharsetERKN3WTF6StringE(document, &charset);
    Require(Is(_ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document), "UTF-8"));
    const String text = WtfAbi::MakeString(u"a\\b");
    Require(_ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(document, &text).impl == text.impl);
    int decoder = 0;
    document->decoder = &decoder;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document10setCharsetERKN3WTF6StringE(document, &charset); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(document, &text); });
    document->decoder = nullptr;
}

void TestLastModified() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    const auto digits = [](const String& text) {
        std::string shape;
        const auto view = WtfAbi::ViewOf(text.impl);
        for (unsigned index = 0; index < view.length; ++index) {
            const char16_t unit = WtfAbi::CodeUnitAt(view, index);
            shape += unit >= '0' && unit <= '9' ? '0' : static_cast<char>(unit);
        }
        return shape;
    };
    Require(digits(_ZNK7WebCore8Document12lastModifiedEv(document)) == "00/00/0000 00:00:00");

    const std::int64_t seconds = 1'000'150'000;
    GuestTm local{};
    Require(localtime_r_nid_postfix(&seconds, &local));
    char expected[32];
    std::snprintf(expected, sizeof(expected), "%02d/%02d/2001 %02d:%02d:40", local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
    document->overrideLastModified = {1'000'150'000.75, true};
    Require(Is(_ZNK7WebCore8Document12lastModifiedEv(document), expected));
}

void TestBodyAttributes() {
    const auto reference = Parse(u"<html dir=RTL><body bgcolor=red text=blue link='' alink=a>");
    const Document* document = reference.Get();
    Require(Is(_ZNK7WebCore8Document7bgColorEv(document), "red") && Is(_ZNK7WebCore8Document7fgColorEv(document), "blue"));
    Require(Is(_ZNK7WebCore8Document10alinkColorEv(document), "a") && Is(_ZNK7WebCore8Document20linkColorForBindingsEv(document), ""));
    Require(!_ZNK7WebCore8Document10vlinkColorEv(document)->string.impl);
    Require(Is(_ZNK7WebCore8Document3dirEv(document), "rtl"));

    const auto visited = Parse(u"<html dir=Auto><body vlink=v>");
    Require(Is(_ZNK7WebCore8Document10vlinkColorEv(visited.Get()), "v") && Is(_ZNK7WebCore8Document3dirEv(visited.Get()), "auto"));

    const auto frames = Parse(u"<html dir=ltr><frameset bgcolor=red></frameset>");
    Require(_ZNK7WebCore8Document7bgColorEv(frames.Get())->string.impl == WtfAbi::EmptyStringImpl());
    Require(Is(_ZNK7WebCore8Document3dirEv(frames.Get()), "ltr"));
    Require(!_ZNK7WebCore8Document3dirEv(Parse(u"<html dir=up>").Get())->string.impl);
    std::thread([] {
        const auto otherThread = Parse(u"<html dir=rtl>");
        Require(_ZNK7WebCore8Document3dirEv(otherThread.Get())->string.impl == WtfAbi::AtomFrom("rtl").impl);
    }).join();
    Require(!_ZNK7WebCore8Document3dirEv(Parse(u"").Get())->string.impl);
    const auto other = Parse(u"<p dir=rtl>");
    const Dom::Ref<Element> root(Dom::DocumentElementOf(*other));
    const Dom::Ref<Element> paragraph(static_cast<Element*>(Dom::BodyOf(*other)->firstChild));
    Dom::ParserRemoveChild(*Dom::BodyOf(*other), *paragraph);
    Dom::ParserRemoveChild(*other, *root);
    Dom::ParserAppendChild(*other, *paragraph);
    Require(Dom::DocumentElementOf(*other) == paragraph.Get() && !_ZNK7WebCore8Document3dirEv(other.Get())->string.impl);
}

void TestActiveElement() {
    const auto document = Parse(u"<p>x");
    Element* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(body && _ZN7WebCore8Document13activeElementEv(document.Get()) == body);
    const auto frames = Parse(u"<frameset></frameset>");
    Require(_ZN7WebCore8Document13activeElementEv(frames.Get()) == _ZNK7WebCore8Document14bodyOrFramesetEv(frames.Get()));
    document->focusedElement = body;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document13activeElementEv(document.Get()); });
    document->focusedElement = nullptr;
}

struct EncodingCase {
    std::string_view bytes;
    std::u16string_view encoding;
    std::string_view name;
};

Dom::Ref<Document> ReadPage(std::string_view bytes, std::u16string_view encoding, std::u16string_view mimeType) {
    const DocumentSource source{{bytes.begin(), bytes.end()}, std::u16string(encoding), {}, mimeType != u"text/plain", std::u16string(mimeType)};
    DocumentReader reader(source, {}, nullptr, "Document state tests");
    reader.Read(source.bytes, true);
    return Dom::Ref<Document>(&reader.Document());
}

void TestEncodingOfAPage() {
    using namespace std::string_view_literals;
    constexpr EncodingCase Cases[] = {
        {"", u"", "windows-1252"}, {"x\xe9", u"", "windows-1252"}, {"x", u"Latin1", "windows-1252"}, {"x", u"utf8", "UTF-8"},
        {"x\0"sv, u"unicode", "UTF-16LE"}, {"\0x"sv, u"unicodeFFFE", "UTF-16BE"}, {"<meta charset=utf-16><p>x", u"", "UTF-8"},
        {"<?xml version='1.0' encoding='utf-8'?>", u"", "UTF-8"}, {"\xef\xbb\xbfx", u"latin1", "UTF-8"}, {"\xff\xfex\0"sv, u"latin1", "UTF-16LE"},
        {"\xfe\xff\0x"sv, u"latin1", "UTF-16BE"}, {"<\0?\0x\0m\0l\0>\0"sv, u"", "UTF-16LE"}, {"\0<\0?\0x\0m\0l\0>"sv, u"", "UTF-16BE"},
    };
    for (const EncodingCase& test : Cases) {
        const auto document = ReadPage(test.bytes, test.encoding, u"text/html");
        Require(Is(_ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(document.Get()), test.name));
        const String text = WtfAbi::MakeString(u"a\\b");
        Require(_ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(document.Get(), &text).impl == text.impl);
    }
}

void TestPage() {
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(ReadPage("x", u"", u"text/plain").Get()), "text/plain"));
    const auto reference = ReadPage("<input autofocus>", u"utf-8", u"Text/HTML");
    Document* document = reference.Get();
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "Text/HTML"));
    document->overriddenMIMEType = WtfAbi::MakeString(u"a/b");
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "a/b"));

    Require(_ZNK7WebCore8Document11topDocumentEv(document) == document && Is(_ZNK7WebCore8Document10designModeEv(document), "off"));
    Require(_ZNK7WebCore8Document12lastModifiedEv(document).impl && _ZNK7WebCore8Document17viewportArgumentsEv(document).width == -1);
    const String charset = WtfAbi::MakeString(u"utf-8");
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document10setCharsetERKN3WTF6StringE(document, &charset); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document28setNeedsDOMWindowResizeEventEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document16styleRecalcCountEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document13activeElementEv(document); });
    Require(!document->needsDOMWindowResizeEvent);
}

void TestFrame() {
    const auto reference = Parse(u"");
    Document* document = reference.Get();
    int object = 0;
    DefaultWeakPtrImpl frame{1, &object};
    document->frame = &frame;
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document11topDocumentEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document20isRunningUserScriptsEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document23setAsRunningUserScriptsEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document28setNeedsDOMWindowResizeEventEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document17viewportArgumentsEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document11contentTypeEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document12lastModifiedEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore8Document13activeElementEv(document); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document10designModeEv(document); });
    document->designMode = DesignMode::Off;
    Require(Is(_ZNK7WebCore8Document10designModeEv(document), "off"));
    document->designMode = DesignMode::On;
    Require(Is(_ZNK7WebCore8Document10designModeEv(document), "on"));
    document->overriddenMIMEType = WtfAbi::MakeString(u"a/b");
    Require(Is(_ZNK7WebCore8Document11contentTypeEv(document), "a/b"));
    document->overrideLastModified = {1, true};
    Require(_ZNK7WebCore8Document12lastModifiedEv(document).impl);
    document->frame = nullptr;
    RequireThrows<std::invalid_argument>([] { _ZNK7WebCore8Document11topDocumentEv(nullptr); });
}

}

int main() {
    ProgramSdkVersion::Set(0x06000000u);
    TestFlags();
    TestStyleRecalcCountInEveryProgram();
    TestViewport();
    TestViewportMeta();
    TestViewportMetaInEveryProgram();
    TestViewportResultInEveryProgram();
    TestViewportKeptByInsertion();
    TestWheelHandlers();
    TestStorageAccess();
    TestXml();
    TestText();
    TestLastModified();
    TestBodyAttributes();
    TestActiveElement();
    TestEncodingOfAPage();
    TestPage();
    TestFrame();
    std::puts("Document state tests passed");
    return 0;
}
