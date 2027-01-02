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
#include <type_traits>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Ref;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::String;
using WtfAbi::StringImpl;

constexpr std::string_view XLink = "http://www.w3.org/1999/xlink";
constexpr std::string_view Xml = "http://www.w3.org/XML/1998/namespace";
constexpr std::string_view Xmlns = "http://www.w3.org/2000/xmlns/";

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "Element attribute check failed at line %u\n", static_cast<unsigned>(location.line()));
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

AtomString Atom(std::string_view text) {
    return AtomString{WtfAbi::AtomFrom(text)};
}

bool Is(const StringImpl* string, std::string_view text) {
    return WtfAbi::EqualsLiteral(string, text);
}

Ref<Document> Parse(std::u16string_view text, const Dom::ParserEnvironment& environment = {true, false}, std::u16string_view base = u"http://host/dir/page.html") {
    const WtfAbi::URL none{};
    const String address = WtfAbi::MakeString(base);
    OwnedUrl url;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&url, &none, &address, nullptr);
    return Html::ParseDocument(text, environment, url);
}

Element* ById(const Document& document, std::string_view id) {
    const AtomString atom = Atom(id);
    Element* element = _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
    Require(element != nullptr);
    return element;
}

Ref<Attr> NodeOf(Element* element, std::string_view qualifiedName) {
    const AtomString name = Atom(qualifiedName);
    return _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(element, &name);
}

Ref<Attr> NodeOf(Element* element, const AtomString& namespaceURI, std::string_view localName) {
    const AtomString name = Atom(localName);
    return _ZN7WebCore7Element18getAttributeNodeNSERKN3WTF10AtomStringES4_(element, &namespaceURI, &name);
}

const StringImpl* ValueOf(const Ref<Attr>& node) {
    return _ZNK7WebCore4Attr5valueEv(node.Get())->string.impl;
}

void SetAttribute(Element& element, NodeName name, const AtomString& value) {
    const Dom::NewAttribute attributes[] = {{Markup::NameForNode(name), value.string}};
    Dom::ParserSetAttributes(element, attributes);
}

void TestFindingNodes() {
    const auto document = Parse(u"<p id=a Title=x STYLE='color: red'><svg id=s viewBox=y xlink:href=z xmlns:xlink=http://www.w3.org/1999/xlink><g id=g></g></svg><i></i>");
    Element* a = ById(*document, "a");
    Element* s = ById(*document, "s");

    Require(Is(ValueOf(NodeOf(a, "TITLE")), "x") && Is(ValueOf(NodeOf(a, "style")), "color: red"));
    Require(!NodeOf(a, "missing") && !NodeOf(Dom::ParentElement(*a), "id") && !NodeOf(a, ""));
    const Ref<Attr> title = NodeOf(a, "title");
    Require(title.Get() == NodeOf(a, "Title").Get() && title.Get() == NodeOf(a, AtomString{}, "title").Get());
    Require(title->element == a && Is(title->name->m_localName, "title") && title->refCountAndParentBit == 2 * NodeRefCountIncrement);
    Require(title->treeScope == &document->scope && !title->parentNode && title->nodeFlags == NodeFlagIsParsingChildrenFinished);
    Require(Dom::HasFlag(*a, NodeFlagHasSyntheticAttrChildNodes) && !Dom::HasFlag(*ById(*document, "g"), NodeFlagHasSyntheticAttrChildNodes));
    Require(static_cast<const NodeVtable*>(title->vtable)->nodeType(title.Get()) == 2);

    Require(!NodeOf(s, "viewbox") && Is(ValueOf(NodeOf(s, "viewBox")), "y"));
    const Ref<Attr> link = NodeOf(s, "xlink:href");
    Require(link && link.Get() == NodeOf(s, Atom(XLink), "href").Get() && !NodeOf(s, "href") && !NodeOf(s, AtomString{}, "href"));
    const auto both = Parse(u"<svg><a id=both xlink:href=old href=new />");
    const Ref<Attr> old = NodeOf(ById(*both, "both"), "xlink:href");
    const Ref<Attr> address = NodeOf(ById(*both, "both"), "href");
    Require(old.Get() != address.Get() && Is(ValueOf(old), "old") && Is(ValueOf(address), "new"));
    Require(!NodeOf(a, Atom(XLink), "title") && NodeOf(a, Atom(""), "title").Get() == title.Get());
}

void TestNodesAndTheirElement() {
    const auto document = Parse(u"<body>");
    const auto count = document->referencingNodeCount;
    const AtomString value = Atom("only on this element");
    auto element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    SetAttribute(*element, NodeName::nameAttr, value);
    Ref<Attr> kept = NodeOf(element.Get(), "name");
    Require(document->referencingNodeCount == count + 2);
    _ZNK7WebCore7Element10attributesEv(element.Get());
    _ZN7WebCore12DOMTokenList6tokensEv(_ZN7WebCore7Element9classListEv(element.Get()));

    element = nullptr;
    Require(document->referencingNodeCount == count + 1 && !kept->element && kept->refCountAndParentBit == NodeRefCountIncrement);
    Require(kept->standaloneValue == value.string.impl && ValueOf(kept) == value.string.impl && value.string.impl->refCount == 4);
    Require(Is(_ZNK7WebCore4Node11textContentEb(kept.Get(), false).impl, "only on this element"));
    const WebCore::QualifiedNameImpl* name = kept->name;
    const auto nameReferences = name->m_refCount;
    kept = nullptr;
    Require(document->referencingNodeCount == count && value.string.impl->refCount == 2 && name->m_refCount == nameReferences - 1);
}

void TestPositions() {
    const auto document = Parse(u"<body><p id=a><b id=b class=x></b></p><p id=c class=y>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    Element* c = ById(*document, "c");
    const auto position = [](Node* self, Node* other) { return _ZN7WebCore4Node23compareDocumentPositionERS0_(self, other); };
    const Ref<Attr> idOfA = NodeOf(a, "id");
    const Ref<Attr> idOfB = NodeOf(b, "id");
    const Ref<Attr> classOfB = NodeOf(b, "class");
    const Ref<Attr> idOfC = NodeOf(c, "id");

    Require(position(idOfB.Get(), idOfB.Get()) == 0);
    Require(position(idOfB.Get(), classOfB.Get()) == 0x24 && position(classOfB.Get(), idOfB.Get()) == 0x22);
    Require(position(b, idOfB.Get()) == 0x14 && position(idOfB.Get(), b) == 0x0a);
    Require(position(a, idOfB.Get()) == 0x14 && position(idOfB.Get(), a) == 0x0a);
    Require(position(idOfA.Get(), b) == 0x04 && position(b, idOfA.Get()) == 0x02);
    Require(position(idOfA.Get(), classOfB.Get()) == 0x04 && position(classOfB.Get(), idOfA.Get()) == 0x02);
    Require(position(idOfB.Get(), c) == 0x04 && position(c, idOfB.Get()) == 0x02);
    Require(position(idOfC.Get(), classOfB.Get()) == 0x02 && position(document.Get(), idOfC.Get()) == 0x14);

    auto other = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    SetAttribute(*other, NodeName::nameAttr, Atom("n"));
    const Ref<Attr> outside = NodeOf(other.Get(), "name");
    const unsigned fromOutside = position(outside.Get(), a);
    const unsigned toOutside = position(a, outside.Get());
    Require((fromOutside == 0x23 && toOutside == 0x25) || (fromOutside == 0x25 && toOutside == 0x23));
    Require(position(other.Get(), outside.Get()) == 0x14);
    other = nullptr;
    Require(position(outside.Get(), a) == fromOutside && position(a, outside.Get()) == toOutside);
}

void TestEquality() {
    const auto document = Parse(u"<p id=a class=x title=x lang=y></p><svg id=s><g id=g class=x xlink:href=x /></svg>");
    Element* a = ById(*document, "a");
    Element* g = ById(*document, "g");
    const auto areEqual = [](const Ref<Attr>& left, Node* right) { return _ZNK7WebCore4Node11isEqualNodeEPS0_(left.Get(), right); };
    const Ref<Attr> classOfA = NodeOf(a, "class");
    Require(areEqual(classOfA, classOfA.Get()) && areEqual(classOfA, NodeOf(g, "class").Get()));
    Require(!areEqual(classOfA, NodeOf(a, "title").Get()) && !areEqual(classOfA, NodeOf(g, "xlink:href").Get()));
    Require(!areEqual(NodeOf(a, "id"), NodeOf(g, "id").Get()) && !areEqual(classOfA, a) && !areEqual(classOfA, nullptr));
    Require(Is(_ZNK7WebCore4Node11textContentEb(NodeOf(a, "lang").Get(), true).impl, "y"));

    auto element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    SetAttribute(*element, NodeName::nameAttr, AtomString{});
    const Ref<Attr> withoutValue = NodeOf(element.Get(), "name");
    const String text = _ZNK7WebCore4Node11textContentEb(withoutValue.Get(), false);
    Require(!ValueOf(withoutValue) && text.impl && !text.impl->length);
    element = nullptr;
    Require(!withoutValue->element && !ValueOf(withoutValue));
}

void TestNamespacesOfNodes() {
    const auto document = Parse(u"<svg id=s xmlns:xlink=http://www.w3.org/1999/xlink><g id=g class=x /></svg>");
    Ref<Attr> node = NodeOf(ById(*document, "g"), "class");
    const AtomString prefix = Atom("xlink");
    const AtomString namespaceURI = Atom(XLink);
    const AtomString svg = Atom("http://www.w3.org/2000/svg");
    Require(Is(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(node.Get(), &prefix)->string.impl, XLink));
    Require(Is(_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(node.Get(), &namespaceURI)->string.impl, "xlink"));
    Require(_ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(node.Get(), &svg));
    Require(Is(ValueOf(NodeOf(ById(*document, "s"), Atom(Xmlns), "xlink")), XLink));

    auto other = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    SetAttribute(*other, NodeName::nameAttr, Atom("n"));
    node = NodeOf(other.Get(), "name");
    other = nullptr;
    Require(!_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(node.Get(), &prefix)->string.impl);
    Require(!_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(node.Get(), &namespaceURI)->string.impl);
}

void TestAttributeMap() {
    const auto document = Parse(u"<p id=a title=x xml:lang=en></p><i>");
    Element* a = ById(*document, "a");
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(a);
    Require(map && map == _ZNK7WebCore7Element10attributesEv(a) && map->element == a && _ZNK7WebCore12NamedNodeMap6lengthEv(map) == 3);
    const char* const names[] = {"id", "title", "xml:lang"};
    for (unsigned index = 0; index < 3; ++index) {
        const Ref<Attr> node = _ZNK7WebCore12NamedNodeMap4itemEj(map, index);
        Require(node && Is(node->name->m_localName, names[index]) && node.Get() == _ZNK7WebCore12NamedNodeMap4itemEj(map, index).Get());
    }
    Require(!_ZNK7WebCore12NamedNodeMap4itemEj(map, 3) && !_ZNK7WebCore12NamedNodeMap4itemEj(map, 0xffffffffu));

    const AtomString title = Atom("Title");
    const AtomString lowercase = Atom("title");
    const AtomString missing = Atom("missing");
    const AtomString none{};
    const AtomString xml = Atom(Xml);
    Require(_ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE(map, &title).Get() == NodeOf(a, "title").Get());
    Require(!_ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE(map, &missing));
    Require(_ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(map, &none, &lowercase).Get() == NodeOf(a, "title").Get());
    Require(!_ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(map, &none, &title));
    Require(!_ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(map, &xml, &lowercase));

    NamedNodeMap* empty = _ZNK7WebCore7Element10attributesEv(_ZNK7WebCore8Document4bodyEv(document.Get()));
    Require(_ZNK7WebCore12NamedNodeMap6lengthEv(empty) == 0 && !_ZNK7WebCore12NamedNodeMap4itemEj(empty, 0));

    const auto count = document->referencingNodeCount;
    Element* detached = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a)).Leak();
    NamedNodeMap* ofDetached = _ZNK7WebCore7Element10attributesEv(detached);
    _ZN7WebCore12NamedNodeMap3refEv(ofDetached);
    Require(detached->refCountAndParentBit == 2 * NodeRefCountIncrement);
    _ZN7WebCore12NamedNodeMap5derefEv(ofDetached);
    Require(detached->refCountAndParentBit == NodeRefCountIncrement && document->referencingNodeCount == count + 1);
    _ZN7WebCore12NamedNodeMap5derefEv(ofDetached);
    Require(document->referencingNodeCount == count);
}

void TestClassList() {
    const auto document = Parse(u"<p id=a class='\tb a\f b\n\u000bc  A\r\u4e2d '></p><p id=none></p><p id=empty class=''></p><p id=spaces class=' \n'></p><p id=one class=one></p>");
    DOMTokenList* list = _ZN7WebCore7Element9classListEv(ById(*document, "a"));
    Require(list == _ZN7WebCore7Element9classListEv(ById(*document, "a")) && list->element == ById(*document, "a"));
    Require(Is(list->attributeName->m_impl->m_localName, "class") && !list->attributeName->m_impl->m_namespace && list->tokensNeedUpdating);
    const auto contains = [](const DOMTokenList* tokens, std::string_view text) {
        const AtomString token = Atom(text);
        return _ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(tokens, &token);
    };
    Require(contains(list, "a") && contains(list, "A") && contains(list, "\vc") && !contains(list, "c") && !contains(list, "") && !contains(list, "b a"));
    const AtomString none{};
    Require(!_ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(list, &none) && !list->tokensNeedUpdating);

    const auto* tokens = _ZN7WebCore12DOMTokenList6tokensEv(list);
    Require(tokens == &list->tokens && tokens->size == 5 && tokens->buffer == _ZN7WebCore12DOMTokenList6tokensEv(list)->buffer);
    const char* const expected[] = {"b", "a", "\vc", "A"};
    for (unsigned index = 0; index < 4; ++index) Require((*tokens)[index].string.impl == Atom(expected[index]).string.impl);
    Require((*tokens)[4].string.impl == WtfAbi::AtomFrom(u"\u4e2d").impl);
    Require(_ZNK7WebCore12DOMTokenList5valueEv(list)->string.impl == ValueOf(NodeOf(ById(*document, "a"), "class")));

    for (const char* id : {"none", "empty", "spaces"}) Require(!_ZN7WebCore12DOMTokenList6tokensEv(_ZN7WebCore7Element9classListEv(ById(*document, id)))->size);
    Require(!_ZNK7WebCore12DOMTokenList5valueEv(_ZN7WebCore7Element9classListEv(ById(*document, "none")))->string.impl);
    Require(Is(_ZNK7WebCore12DOMTokenList5valueEv(_ZN7WebCore7Element9classListEv(ById(*document, "empty")))->string.impl, ""));
    Element* one = ById(*document, "one");
    DOMTokenList* changed = _ZN7WebCore7Element9classListEv(one);
    Require(contains(changed, "one"));
    AtomString other = Atom("other");
    std::swap(const_cast<Attribute&>(Dom::AttributesOf(*one)[1]).value, other.string.impl);
    changed->tokensNeedUpdating = 1;
    Require(contains(changed, "other") && !contains(changed, "one"));

    Element* withoutClass = ById(*document, "none");
    const Dom::NewAttribute added[] = {{Markup::NameForNode(NodeName::classAttr), Atom("x y").string}};
    Dom::MergeAttributes(*withoutClass, added);
    Require(_ZN7WebCore12DOMTokenList6tokensEv(_ZN7WebCore7Element9classListEv(withoutClass))->size == 2);
}

void TestUrls() {
    constexpr std::u16string_view text = u"<base href=../base/><a id=a href=' x?\u00e4\n' name=y></a><a id=empty href=''></a><a id=spaces href=' '></a><a id=invalid href=' http://[x '></a><a id=none></a><p id=p href=x></p>"
        u"<map><area id=area href=http://other/z></map><svg><a id=both xlink:href=old href=new /><a id=old xlink:href=old /><a id=hidden href='' xlink:href=old /></svg>";
    const auto document = Parse(text);
    const auto link = [&](std::string_view id) { return _ZNK7WebCore7Element15absoluteLinkURLEv(ById(*document, id)); };
    Require(Is(link("a").impl, "http://host/base/x?%C3%A4") && Is(link("area").impl, "http://other/z"));
    Require(Is(link("both").impl, "http://host/base/new") && Is(link("old").impl, "http://host/base/old"));
    Require(Is(link("spaces").impl, "http://host/base/") && Is(link("invalid").impl, "http://[x"));
    for (const char* id : {"empty", "none", "p", "hidden"}) Require(!link(id).impl);

    const auto addressIn = [](const Document& page, std::string_view id, NodeName attribute) {
        const WebCore::QualifiedName name{Markup::NameForNode(attribute).Get()};
        return _ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE(ById(page, id), &name);
    };
    const auto address = [&](std::string_view id, NodeName attribute) { return addressIn(*document, id, attribute); };
    Require(Is(address("a", NodeName::hrefAttr).impl, "http://host/base/x?%C3%A4") && Is(address("a", NodeName::nameAttr).impl, "http://host/base/y"));
    Require(Is(address("empty", NodeName::hrefAttr).impl, "http://host/base/") && Is(address("p", NodeName::hrefAttr).impl, "http://host/base/x"));
    Require(Is(address("invalid", NodeName::hrefAttr).impl, " http://[x "));
    Require(!address("none", NodeName::hrefAttr).impl && !address("both", NodeName::srcAttr).impl);

    const auto withoutValue = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    SetAttribute(*withoutValue, NodeName::hrefAttr, AtomString{});
    Require(!Dom::HasFlag(*withoutValue, NodeFlagIsLink) && !_ZNK7WebCore7Element15absoluteLinkURLEv(withoutValue.Get()).impl);
    withoutValue->nodeFlags |= NodeFlagIsLink;
    Require(!_ZNK7WebCore7Element15absoluteLinkURLEv(withoutValue.Get()).impl);
    const Dom::NewAttribute emptyAddress[] = {{Markup::NameForNode(NodeName::hrefAttr), String()}};
    Dom::MergeAttributes(*ById(*document, "old"), emptyAddress);
    Require(Is(link("old").impl, "http://host/base/old"));

    const auto encoded = Parse(text, {true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(u"windows-1252"), {}}});
    Require(Is(_ZNK7WebCore7Element15absoluteLinkURLEv(ById(*encoded, "a")).impl, "http://host/base/x?%E4"));
    Require(Is(addressIn(*encoded, "a", NodeName::hrefAttr).impl, "http://host/base/x?%E4"));

    const auto restricted = Parse(u"<meta http-equiv=content-security-policy content=\"base-uri 'self'\"><base href=http://host/other/><a id=a href=x name=y>", {true, false, {}, Dom::LoadedPage{WtfAbi::MakeString(u"text/html"), WtfAbi::MakeString(u"UTF-8"), {}}}, u"blob:http://host/1");
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore7Element15absoluteLinkURLEv(ById(*restricted, "a")); });
    RequireThrows<std::runtime_error>([&] { addressIn(*restricted, "a", NodeName::nameAttr); });
    Require(!addressIn(*restricted, "a", NodeName::srcAttr).impl);
}

void TestLanguages() {
    struct Case {
        std::u16string_view text;
        const char* language;
    };
    constexpr Case cases[] = {
        {u"<p id=x>", nullptr},
        {u"<p id=x lang=de>", "de"},
        {u"<html lang=en><div lang=de><p><b id=x>", "de"},
        {u"<html lang=en><p id=x lang=''>", ""},
        {u"<html lang=en><p id=x xml:lang=fr>", "en"},
        {u"<html lang=en><svg><g lang=de xml:lang=fr><g id=x>", "fr"},
        {u"<html lang=en><svg><g xml:lang=fr lang=de><g id=x>", "fr"},
        {u"<html lang=en><svg><g xml:lang=''><g id=x>", ""},
        {u"<meta http-equiv=content-language content='de, en'><p id=x>", "de, en"},
        {u"<p id=x>a<meta http-equiv=content-language content=fr>", "fr"},
        {u"<meta http-equiv=content-language content=fr><meta http-equiv=content-language content=ja><p id=x>", "ja"},
        {u"<meta http-equiv=content-language content=fr><html lang=en><p id=x>", "en"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(test.text);
        const AtomString language = _ZNK7WebCore7Element24computeInheritedLanguageEv(ById(*document, "x"));
        Require(test.language ? Is(language.string.impl, test.language) : !language.string.impl);
        Require(!language.string.impl || !language.string.impl->length || language.string.impl == Atom(test.language).string.impl);
    }

    const auto document = Parse(u"<body>");
    const auto element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    const Dom::NewAttribute attributes[] = {{Markup::Name(String(), Atom("lang").string, Atom("urn:other").string), Atom("de").string}};
    Dom::ParserSetAttributes(*element, attributes);
    Require(!_ZNK7WebCore7Element24computeInheritedLanguageEv(element.Get()).string.impl);

    const auto german = Parse(u"<meta http-equiv=content-language content=de>");
    const auto detached = Dom::CreateElement(*german, Markup::NameForNode(Dom::ElementName::HTML_a));
    Require(Is(_ZNK7WebCore7Element24computeInheritedLanguageEv(detached.Get()).string.impl, "de"));
}

void TestStopsForAttributesToSynchronize() {
    const auto document = Parse(u"<p id=a style=x class=y title=z>");
    Element* a = ById(*document, "a");
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(a);
    const Ref<Attr> style = NodeOf(a, "style");
    std::uint32_t& flags = a->elementData->arraySizeAndFlags;
    flags |= ElementDataFlagStyleAttributeIsDirty;
    RequireThrows<std::runtime_error>([&] { NodeOf(a, "style"); });
    RequireThrows<std::runtime_error>([&] { NodeOf(a, AtomString{}, "style"); });
    RequireThrows<std::runtime_error>([&] { ValueOf(style); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore12NamedNodeMap6lengthEv(map); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore12NamedNodeMap4itemEj(map, 0); });
    Require(Is(ValueOf(NodeOf(a, "title")), "z"));
    flags &= ~ElementDataFlagStyleAttributeIsDirty;
    flags |= ElementDataFlagAnimatedSVGAttributesAreDirty;
    RequireThrows<std::runtime_error>([&] { NodeOf(a, "title"); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore12DOMTokenList6tokensEv(_ZN7WebCore7Element9classListEv(a)); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore12NamedNodeMap6lengthEv(map); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore12NamedNodeMap4itemEj(map, 0); });
    flags &= ~ElementDataFlagAnimatedSVGAttributesAreDirty;
    Require(Is(ValueOf(style), "x"));
}

void TestStopsBeforeFreeingOrMoving() {
    const auto document = Parse(u"<body>");
    const auto other = Parse(u"<p id=a>");
    Element* element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a)).Leak();
    constexpr std::uint64_t otherBits = ~CompactPointerMask & 0x5555555555555555;
    element->rareDataWithBitfields = otherBits;
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(element);
    DOMTokenList* list = _ZN7WebCore7Element9classListEv(element);
    auto* data = reinterpret_cast<ElementRareData*>(element->rareDataWithBitfields & CompactPointerMask);
    Require((element->rareDataWithBitfields & ~CompactPointerMask) == otherBits);
    Require(data->isElementRareData == 1 && data->attributeMap == map && data->classList == list);
    Require(data->minimumSizeForResizing.x == 0x7fffffc0 && data->minimumSizeForResizing.y == 0x7fffffc0);
    const auto count = document->referencingNodeCount;
    const auto requireStop = [&](auto*& member) {
        member = reinterpret_cast<std::remove_reference_t<decltype(member)>>(element);
        RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(element); });
        member = nullptr;
        Require(document->referencingNodeCount == count && data->attributeMap == map);
    };
    for (void** member : {&map->wrapper, &list->isSupportedToken, &data->nodeLists, &data->mutationObserverData, &data->computedStyle, &data->dataset, &data->shadowRoot,
             &data->customElementReactionQueue, &data->intersectionObserverData, &data->resizeObserverData, &data->partNames})
        requireStop(*member);
    requireStop(data->animationRareData.buffer);
    requireStop(data->beforePseudoElement);
    requireStop(data->afterPseudoElement);
    requireStop(data->partList);
    _ZN7WebCore4Node14removedLastRefEv(element);
    Require(document->referencingNodeCount == count - 1);

    element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a)).Leak();
    SetAttribute(*element, NodeName::nameAttr, Atom("n"));
    Attr* attribute = NodeOf(element, "name").Get();
    attribute->style = element;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(element); });
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(attribute); });
    attribute->style = nullptr;
    attribute->nodeFlags |= NodeFlagHasEventTargetData;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(element); });
    Require(attribute->element == element && document->referencingNodeCount == count + 1);
    {
        const Ref<Attr> kept(attribute);
        _ZN7WebCore4Node14removedLastRefEv(element);
        Require(!attribute->element && Is(ValueOf(kept), "n") && document->referencingNodeCount == count);
        attribute->nodeFlags &= ~NodeFlagHasEventTargetData;
    }
    Require(document->referencingNodeCount == count - 1);

    Element* a = ById(*other, "a");
    const Ref<Attr> node = NodeOf(a, "id");
    RequireThrows<std::runtime_error>([&] { Dom::ParserAppendChild(*_ZNK7WebCore8Document4bodyEv(document.Get()), *a); });
    Require(a->treeScope == &other->scope && node->treeScope == &other->scope);
}

template <typename TException>
void RequireAllStop(Element* element, Attr* node, NamedNodeMap* map, DOMTokenList* list) {
    const AtomString atom = Atom("id");
    const WebCore::QualifiedName name{Markup::NameForNode(NodeName::idAttr).Get()};
    RequireThrows<TException>([&] { _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(element, &atom); });
    RequireThrows<TException>([&] { _ZN7WebCore7Element18getAttributeNodeNSERKN3WTF10AtomStringES4_(element, &atom, &atom); });
    RequireThrows<TException>([&] { _ZNK7WebCore7Element10attributesEv(element); });
    RequireThrows<TException>([&] { _ZN7WebCore7Element9classListEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE(element, &name); });
    RequireThrows<TException>([&] { _ZNK7WebCore7Element15absoluteLinkURLEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore7Element24computeInheritedLanguageEv(element); });
    RequireThrows<TException>([&] { _ZNK7WebCore4Attr5valueEv(node); });
    RequireThrows<TException>([&] { _ZN7WebCore12NamedNodeMap3refEv(map); });
    RequireThrows<TException>([&] { _ZN7WebCore12NamedNodeMap5derefEv(map); });
    RequireThrows<TException>([&] { _ZNK7WebCore12NamedNodeMap6lengthEv(map); });
    RequireThrows<TException>([&] { _ZNK7WebCore12NamedNodeMap4itemEj(map, 0); });
    RequireThrows<TException>([&] { _ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE(map, &atom); });
    RequireThrows<TException>([&] { _ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(map, &atom, &atom); });
    RequireThrows<TException>([&] { _ZNK7WebCore12DOMTokenList5valueEv(list); });
    RequireThrows<TException>([&] { _ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(list, &atom); });
    RequireThrows<TException>([&] { _ZN7WebCore12DOMTokenList6tokensEv(list); });
}

void TestInvalidPointers() {
    RequireAllStop<std::invalid_argument>(nullptr, nullptr, nullptr, nullptr);
    const auto unreadable = std::uintptr_t{8};
    RequireAllStop<std::invalid_argument>(reinterpret_cast<Element*>(unreadable), reinterpret_cast<Attr*>(unreadable), reinterpret_cast<NamedNodeMap*>(unreadable),
        reinterpret_cast<DOMTokenList*>(unreadable));
    const auto document = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    const Ref<Attr> node = NodeOf(a, "id");
    NamedNodeMap withoutElement{};
    DOMTokenList withoutMembers{};
    node->element = reinterpret_cast<Element*>(unreadable);
    RequireThrows<std::invalid_argument>([&] { ValueOf(node); });
    node->element = a;
    RequireThrows<std::invalid_argument>([&] { _ZNK7WebCore12NamedNodeMap6lengthEv(&withoutElement); });
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore12DOMTokenList6tokensEv(&withoutMembers); });
    withoutMembers.element = a;
    RequireThrows<std::invalid_argument>([&] { _ZNK7WebCore12DOMTokenList5valueEv(&withoutMembers); });
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(a, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE(a, nullptr); });
}

void TestOtherWebKits() {
    const auto document = Parse(u"<a id=a href=x class=y>");
    Element* a = ById(*document, "a");
    const Ref<Attr> node = NodeOf(a, "id");
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(a);
    DOMTokenList* list = _ZN7WebCore7Element9classListEv(a);
    const auto references = a->refCountAndParentBit;
    for (const std::uint32_t version : {1u, 0x05ffffffu, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        RequireAllStop<std::runtime_error>(a, node.Get(), map, list);
    }
    Require(a->refCountAndParentBit == references && list->tokensNeedUpdating);
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(Is(ValueOf(NodeOf(a, "id")), "a") && _ZN7WebCore12DOMTokenList6tokensEv(list)->size == 1);
    }
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        TestFindingNodes();
        TestNodesAndTheirElement();
        TestPositions();
        TestEquality();
        TestNamespacesOfNodes();
        TestAttributeMap();
        TestClassList();
        TestUrls();
        TestLanguages();
        TestStopsForAttributesToSynchronize();
        TestStopsBeforeFreeingOrMoving();
        TestInvalidPointers();
        TestOtherWebKits();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("element attribute tests passed");
    return 0;
}
