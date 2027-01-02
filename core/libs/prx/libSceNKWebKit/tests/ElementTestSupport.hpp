#pragma once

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

namespace NKWebKit::ElementTests {

using namespace WebCoreAbi;
using Dom::ElementName;
using Dom::Ref;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::String;
using WtfAbi::StringImpl;

inline void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Element check failed at line %u\n", static_cast<unsigned>(location.line()));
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

inline bool Is(const String& string, std::string_view text) {
    return WtfAbi::EqualsLiteral(string.impl, text);
}

inline Dom::ParserEnvironment PageWithEncoding(std::u16string_view encoding) {
    return {true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(encoding), {}}};
}

inline Ref<Document> Parse(std::u16string_view text, const Dom::ParserEnvironment& environment = {true, false}, std::u16string_view address = u"http://host/dir/page.html") {
    const WtfAbi::URL none{};
    const String addressText = WtfAbi::MakeString(address);
    OwnedUrl url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &none, &addressText, nullptr);
    return Html::ParseDocument(text, environment, url);
}

inline Element* ById(const Document& document, std::string_view id, std::source_location location = std::source_location::current()) {
    const AtomString atom{WtfAbi::AtomFrom(id)};
    Element* element = _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
    Require(element != nullptr, location);
    return element;
}

inline Ref<Element> Create(Document& document, ElementName name) {
    return Dom::CreateElement(document, Markup::NameForNode(name));
}

inline Ref<Element> CreateSvg(Document& document, std::string_view name) {
    return Dom::CreateElement(document, Markup::Name(String(), WtfAbi::AtomFrom(name), Markup::NamespaceURI(Markup::Namespace::SVG)));
}

inline void SetFirstAttribute(Element& element, NodeName name, const String& value) {
    Require(Dom::AttributesOf(element).empty());
    const Dom::NewAttribute attributes[] = {{Markup::NameForNode(name), value.impl ? WtfAbi::AtomFrom(Dom::UnitsOf(value.impl)) : String()}};
    Dom::ParserSetAttributes(element, attributes);
}

inline Ref<Element> CreateWith(Document& document, ElementName name, NodeName attribute, const String& value) {
    const auto element = Create(document, name);
    SetFirstAttribute(*element, attribute, value);
    return element;
}

template <typename TException, typename... TFunctions>
void RequireAllThrow(const Element* element, std::source_location location, TFunctions... functions) {
    (RequireThrows<TException>([&] { functions(element); }, location), ...);
}

template <typename... TFunctions>
void RequireStops(const Element* element, TFunctions... functions) {
    const std::source_location location = std::source_location::current();
    RequireAllThrow<std::invalid_argument>(nullptr, location, functions...);
    RequireAllThrow<std::invalid_argument>(reinterpret_cast<const Element*>(std::uintptr_t{8}), location, functions...);
    for (const std::uint32_t version : {1u, 0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        RequireAllThrow<std::runtime_error>(element, location, functions...);
    }
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        (functions(element), ...);
    }
}

inline int RunTests(void (*tests)()) {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        tests();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("element tests passed");
    return 0;
}

}
