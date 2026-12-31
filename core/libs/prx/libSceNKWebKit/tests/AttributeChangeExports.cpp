#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;
using WebCore::QualifiedName;

constexpr std::string_view XLink = "http://www.w3.org/1999/xlink";
constexpr std::string_view Xml = "http://www.w3.org/XML/1998/namespace";
constexpr std::string_view Xmlns = "http://www.w3.org/2000/xmlns/";

constexpr int NoError = -1;
constexpr int InvalidCharacterError = 3;
constexpr int NotFoundError = 5;
constexpr int InUseAttributeError = 7;
constexpr int SyntaxError = 9;
constexpr int NamespaceError = 11;

AtomString Atom(std::string_view text) {
    return AtomString{WtfAbi::AtomFrom(text)};
}

AtomString Atom(std::u16string_view text) {
    return AtomString{WtfAbi::AtomFrom(text)};
}

struct AttributeName {
    explicit AttributeName(NodeName nodeName) : name(Markup::NameForNode(nodeName)) {}
    AttributeName(std::string_view prefix, std::string_view localName, std::string_view namespaceURI)
        : name(prefix.empty() ? String() : WtfAbi::AtomFrom(prefix), WtfAbi::AtomFrom(localName), namespaceURI.empty() ? String() : WtfAbi::AtomFrom(namespaceURI)) {}

    const QualifiedName* operator&() const { return &value; }

    Markup::Name name;
    QualifiedName value{name.Get()};
};

int ErrorOf(const ExceptionOrVoid& result) {
    Require(result.hasValue || !result.exception.message);
    return result.hasValue ? NoError : result.exception.code;
}

int Set(Element* element, const AtomString& name, const AtomString& value) {
    return ErrorOf(_ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(element, &name, &value));
}

int Set(Element* element, std::string_view name, std::string_view value) {
    return Set(element, Atom(name), Atom(value));
}

int Set(Element* element, std::string_view namespaceURI, std::string_view name, std::string_view value) {
    const AtomString namespaceAtom = namespaceURI.empty() ? AtomString{} : Atom(namespaceURI);
    const AtomString nameAtom = Atom(name);
    const AtomString valueAtom = Atom(value);
    return ErrorOf(_ZN7WebCore7Element14setAttributeNSERKN3WTF10AtomStringES4_S4_(element, &namespaceAtom, &nameAtom, &valueAtom));
}

bool Remove(Element* element, std::string_view name) {
    const AtomString atom = Atom(name);
    return _ZN7WebCore7Element15removeAttributeERKN3WTF10AtomStringE(element, &atom);
}

Ref<Attr> NodeOf(Element* element, std::string_view name) {
    const AtomString atom = Atom(name);
    return _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(element, &atom);
}

const String& ValueOf(const Ref<Attr>& node) {
    return _ZNK7WebCore4Attr5valueEv(node.Get())->string;
}

struct NodeResult {
    explicit NodeResult(const ExceptionOrNode& result) : error(result.hasValue ? NoError : result.exception.code), node(Ref<Attr>::Adopt(result.hasValue ? static_cast<Attr*>(result.value) : nullptr)) {}

    int error;
    Ref<Attr> node;
};

NodeResult SetNode(Element* element, const Ref<Attr>& node) {
    return NodeResult(_ZN7WebCore7Element16setAttributeNodeERNS_4AttrE(element, node.Get()));
}

NodeResult SetNodeNS(Element* element, const Ref<Attr>& node) {
    return NodeResult(_ZN7WebCore7Element18setAttributeNodeNSERNS_4AttrE(element, node.Get()));
}

NodeResult RemoveNode(Element* element, const Ref<Attr>& node) {
    return NodeResult(_ZN7WebCore7Element19removeAttributeNodeERNS_4AttrE(element, node.Get()));
}

Ref<Attr> TakeNode(Element* element, std::string_view name) {
    const AtomString atom = Atom(name);
    NodeResult result(_ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE(_ZNK7WebCore7Element10attributesEv(element), &atom));
    Require(result.error == NoError && result.node && !result.node->element);
    return result.node;
}

std::string TextOf(const StringImpl* string) {
    std::string text;
    for (const char16_t unit : Dom::UnitsOf(string)) text += static_cast<char>(unit);
    return text;
}

std::string AttributesOf(const Element* element) {
    std::string text;
    for (const Attribute& attribute : Dom::AttributesOf(*element)) {
        if (!text.empty()) text += ' ';
        if (attribute.name->m_prefix) text += TextOf(attribute.name->m_prefix) + ':';
        text += TextOf(attribute.name->m_localName) + '=' + TextOf(attribute.value);
    }
    return text;
}

std::string AddressOf(const Element* link) {
    return TextOf(_ZNK7WebCore7Element15absoluteLinkURLEv(link).impl);
}

bool Has(const Element* element, std::string_view attributes) {
    const std::string actual = AttributesOf(element);
    if (actual == attributes) return true;
    std::fprintf(stderr, "attributes: %s\n", actual.c_str());
    return false;
}

Element* FindById(const Document& document, std::string_view id) {
    const AtomString atom = Atom(id);
    return _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
}

void TestSettingAndRemoving() {
    const auto document = Parse(u"<p id=a title=x></p><svg id=s viewBox=y><g id=g xlink:href=z /></svg>");
    Element* a = ById(*document, "a");
    Element* s = ById(*document, "s");
    Element* g = ById(*document, "g");

    Require(Set(a, "TITLE", "Y z") == NoError && Has(a, "id=a title=Y z"));
    Require(Set(a, "Lang", "de") == NoError && Set(a, "data-A", "") == NoError && Has(a, "id=a title=Y z lang=de data-a="));
    Require(Set(s, "viewbox", "1") == NoError && Set(s, "viewBox", "2") == NoError && Has(s, "id=s viewBox=2 viewbox=1"));
    Require(Set(s, "Mixed", "3") == NoError && Has(s, "id=s viewBox=2 viewbox=1 Mixed=3") && Remove(s, "Mixed"));
    Require(Set(g, "xlink:href", "w") == NoError && Has(g, "id=g xlink:href=w"));
    Require(Dom::AttributeValue(*g, NodeName::XLink_hrefAttr) == Atom("w").string.impl);
    Require(Set(g, "a:b", "1") == NoError && Has(g, "id=g xlink:href=w a:b=1") && !Dom::AttributesOf(*g).back().name->m_prefix);

    Require(Remove(a, "tItLe") && !Remove(a, "title") && !Remove(a, "missing") && Has(a, "id=a lang=de data-a="));
    Require(!Remove(s, "VIEWBOX") && Remove(s, "viewbox") && Has(s, "id=s viewBox=2"));
    Require(Set(a, Atom("lang"), AtomString{}) == NoError && Set(a, Atom("missing"), AtomString{}) == NoError && Has(a, "id=a data-a="));
    Require(Remove(a, "data-a") && Remove(a, "id") && Has(a, "") && !Remove(a, "id") && !FindById(*document, "a"));

    Element* body = Dom::BodyOf(*document);
    Require(!body->elementData && !Remove(body, "id") && Set(body, Atom("id"), AtomString{}) == NoError && !body->elementData);
    for (unsigned index = 0; index < 100; ++index) Require(Set(body, "a" + std::to_string(index), std::to_string(index)) == NoError);
    for (unsigned index = 0; index < 100; index += 2) Require(Remove(body, "a" + std::to_string(index)));
    const auto attributes = Dom::AttributesOf(*body);
    Require(attributes.size() == 50);
    for (unsigned index = 0; index < 50; ++index) Require(WtfAbi::EqualsLiteral(attributes[index].name->m_localName, "a" + std::to_string(index * 2 + 1)));
}

void TestOwnValues() {
    const auto document = Parse(u"<p id=a title=first class=second>");
    Element* a = ById(*document, "a");
    const auto valueOf = [&](NodeName name) { return &Dom::ValueOf(*a, name); };
    const AtomString id = Atom("id");
    const AtomString lang = Atom("lang");
    const AttributeName className(NodeName::classAttr);
    Require(ErrorOf(_ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(a, &lang, valueOf(NodeName::titleAttr))) == NoError);
    _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(a, &className, valueOf(NodeName::classAttr));
    Require(ErrorOf(_ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(a, &id, valueOf(NodeName::classAttr))) == NoError);
    Require(Has(a, "id=second title=first class=second lang=first") && FindById(*document, "second") == a && !FindById(*document, "a"));
    const auto* ownName = reinterpret_cast<const QualifiedName*>(&Dom::AttributesOf(*a)[1].name);
    _ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb(a, ownName, false);
    Require(Has(a, "id=second class=second lang=first"));
}

void TestNames() {
    const auto document = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    for (const std::u16string_view name : {u"", u"1a", u"-a", u".a", u" a", u"a ", u"a b", u"a=b", u"a/b", u"a>", u"\u00d7", u"a\u00f7", u"\u00b7a", u"\u0300a", u"\u037e", u"a\u200b", u"\u203fa", u"\u2190", u"\u2ff0", u"\u3000", u"\ufdd0", u"a\ufffe"})
        Require(Set(a, Atom(name), Atom("x")) == InvalidCharacterError);
    for (const std::u16string& name : {std::u16string{0xd800}, std::u16string{u'a', 0xdc00}, std::u16string{0xdc00, 0xd800}, std::u16string{u'a', 0xd800, u'b'}, std::u16string{0xdb80, 0xdc00}})
        Require(Set(a, Atom(name), Atom("x")) == InvalidCharacterError);
    Require(Set(a, AtomString{}, Atom("x")) == InvalidCharacterError && Has(a, "id=a"));

    const std::vector<std::u16string> valid{u"a1", u"_", u"a-.9", u":", u"b:c:d", u":e", u"\u00c0", u"\u00d8", u"\u00f8", u"c\u00b7", u"\u02ff", u"d\u0300", u"e\u036f", u"\u0370", u"\u037d", u"\u037f", u"\u1fff", u"\u200c",
        u"f\u203f", u"g\u2040", u"\u2070", u"\u218f", u"\u2c00", u"\u2fef", u"\u3001", u"\ud7ff", u"\uf900", u"\ufdcf", u"\ufdf0", u"\ufffd", std::u16string{0xd800, 0xdc00}, std::u16string{0xdb7f, 0xdfff}};
    for (const std::u16string& name : valid) Require(Set(a, Atom(name), Atom("x")) == NoError);
    const auto attributes = Dom::AttributesOf(*a);
    Require(attributes.size() == valid.size() + 1);
    for (std::size_t index = 0; index < valid.size(); ++index)
        Require(attributes[index + 1].name->m_localName == Atom(valid[index]).string.impl && !attributes[index + 1].name->m_prefix);
}

void TestNamespaces() {
    const auto document = Parse(u"<p id=a></p><svg><g id=g xlink:href=z />");
    Element* a = ById(*document, "a");
    Element* g = ById(*document, "g");
    for (const std::string_view name : {"", ":", ":a", "a:", "a:b:c", "1:a", "a:1", "a b", "a:-b"}) Require(Set(a, "", name, "x") == InvalidCharacterError && Set(a, "urn:x", name, "x") == InvalidCharacterError);
    struct Case {
        std::string_view namespaceURI;
        std::string_view name;
        int error;
    };
    const Case cases[] = {
        {"", "a:b", NamespaceError}, {"", "xmlns", NamespaceError}, {"", "xmlns:a", NamespaceError}, {"", "xml:lang", NamespaceError}, {"urn:x", "xml:lang", NamespaceError}, {"urn:x", "xmlns", NamespaceError},
        {"urn:x", "xmlns:a", NamespaceError}, {Xmlns, "a", NamespaceError}, {Xmlns, "xml:a", NamespaceError}, {Xmlns, "a:xmlns", NamespaceError}, {Xml, "xmlns:a", NamespaceError}, {"", "Title", NoError},
        {Xmlns, "xmlns", NoError}, {Xmlns, "xmlns:p", NoError}, {Xml, "xml:lang", NoError}, {Xml, "q:space", NoError}, {"urn:x", "p:a", NoError}, {"urn:x", "XML:b", NoError}, {"urn:x", "c", NoError}, {"urn:x", "p:xmlns", NoError},
    };
    for (const Case& test : cases) Require(Set(a, test.namespaceURI, test.name, "x") == test.error);
    Require(Has(a, "id=a Title=x xmlns=x xmlns:p=x xml:lang=x q:space=x p:a=x XML:b=x c=x p:xmlns=x"));

    Require(Set(a, "urn:x", "other:a", "y") == NoError && Set(a, "urn:x", "a", "z") == NoError && Set(a, "", "a", "0") == NoError);
    Require(Has(a, "id=a Title=x xmlns=x xmlns:p=x xml:lang=x q:space=x p:a=z XML:b=x c=x p:xmlns=x a=0"));
    const auto remove = [&](std::string_view namespaceURI, std::string_view localName) {
        const AtomString namespaceAtom = namespaceURI.empty() ? AtomString{} : Atom(namespaceURI);
        const AtomString nameAtom = Atom(localName);
        return _ZN7WebCore7Element17removeAttributeNSERKN3WTF10AtomStringES4_(a, &namespaceAtom, &nameAtom);
    };
    Require(remove("urn:x", "a") && !remove("urn:x", "a") && !remove("urn:x", "p:xmlns") && remove("urn:x", "xmlns") && !remove("", "title") && remove("", "Title") && !remove(Xml, "id"));
    Require(Has(a, "id=a xmlns=x xmlns:p=x xml:lang=x q:space=x XML:b=x c=x a=0"));

    Require(Set(g, XLink, "href", "w") == NoError && Has(g, "id=g xlink:href=w") && Set(g, XLink, "l:title", "t") == NoError && Has(g, "id=g xlink:href=w l:title=t"));
    const AttributeName other("o", "href", XLink);
    const AtomString value = Atom("v");
    _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(g, &other, &value);
    Require(Has(g, "id=g xlink:href=v l:title=t"));
    const AtomString none{};
    _ZN7WebCore7Element34setAttributeWithoutSynchronizationERKNS_13QualifiedNameERKN3WTF10AtomStringE(g, &other, &none);
    _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(g, &other, &none);
    Require(Has(g, "id=g l:title=t"));
}

void TestValues() {
    const auto document = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    const AttributeName size(NodeName::sizeAttr);
    const AttributeName multiple(NodeName::multipleAttr);
    const auto sizeIs = [&](std::string_view text) { return Is(Dom::ValueOf(*a, NodeName::sizeAttr).string, text); };
    for (const auto& [number, text] : {std::pair{0, "0"}, {-1, "-1"}, {2147483647, "2147483647"}, {-2147483647 - 1, "-2147483648"}}) {
        _ZN7WebCore7Element20setIntegralAttributeERKNS_13QualifiedNameEi(a, &size, number);
        Require(sizeIs(text));
        _ZN7WebCore7Element22setTabIndexForBindingsEi(a, number);
        Require(Is(Dom::ValueOf(*a, NodeName::tabindexAttr).string, text));
    }
    for (const auto& [number, text] : {std::pair{7u, "7"}, {0x7fffffffu, "2147483647"}, {0x80000000u, "0"}, {8u, "8"}, {0xffffffffu, "0"}, {0u, "0"}}) {
        _ZN7WebCore7Element28setUnsignedIntegralAttributeERKNS_13QualifiedNameEj(a, &size, number);
        Require(sizeIs(text));
    }
    for (int round = 0; round < 2; ++round) {
        _ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb(a, &multiple, true);
        Require(Dom::AttributeValue(*a, NodeName::multipleAttr) == WtfAbi::EmptyStringImpl());
    }
    for (int round = 0; round < 2; ++round) {
        _ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb(a, &multiple, false);
        Require(!Dom::HasAttribute(*a, NodeName::multipleAttr));
    }
    const AtomString pseudo = Atom("-webkit-x");
    _ZN7WebCore7Element9setPseudoERKN3WTF10AtomStringE(a, &pseudo);
    Require(Has(a, "id=a size=0 tabindex=-2147483648 pseudo=-webkit-x"));
}

void TestHtmlStates() {
    const auto document = Parse(u"<p id=a contenteditable=TRUE><b id=b></b>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    _ZN7WebCore11HTMLElement12setDraggableEb(a, true);
    _ZN7WebCore11HTMLElement13setSpellcheckEb(a, false);
    _ZN7WebCore11HTMLElement12setTranslateEb(a, false);
    Require(Has(a, "id=a contenteditable=TRUE draggable=true spellcheck=false translate=no"));
    Require(!_ZNK7WebCore11HTMLElement10spellcheckEv(b) && !_ZNK7WebCore11HTMLElement9translateEv(b));
    _ZN7WebCore11HTMLElement12setDraggableEb(a, false);
    _ZN7WebCore11HTMLElement13setSpellcheckEb(a, true);
    _ZN7WebCore11HTMLElement12setTranslateEb(a, true);
    Require(Has(a, "id=a contenteditable=TRUE draggable=false spellcheck=true translate=yes"));
    Require(_ZNK7WebCore11HTMLElement10spellcheckEv(b) && _ZNK7WebCore11HTMLElement9translateEv(b));

    const AtomString direction = Atom("RTL");
    const AtomString none{};
    _ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE(b, &direction);
    Require(Has(b, "id=b dir=RTL") && Is(_ZNK7WebCore11HTMLElement3dirEv(b)->string, "rtl"));
    _ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE(b, &none);
    Require(Has(b, "id=b"));

    const auto setEditable = [&](std::u16string_view text) {
        const String state = WtfAbi::MakeString(text);
        return ErrorOf(_ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE(b, &state));
    };
    Require(setEditable(u"True") == NoError && Has(b, "id=b contenteditable=true") && setEditable(u"FALSE") == NoError && Has(b, "id=b contenteditable=false"));
    Require(setEditable(u"PlainText-Only") == NoError && Has(b, "id=b contenteditable=plaintext-only"));
    for (const std::u16string_view text : {u"", u"yes", u" true", u"plaintext", u"inherited"}) Require(setEditable(text) == SyntaxError && Has(b, "id=b contenteditable=plaintext-only"));
    const String nothing;
    Require(ErrorOf(_ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE(b, &nothing)) == SyntaxError);
    Require(setEditable(u"Inherit") == NoError && Has(b, "id=b") && setEditable(u"inherit") == NoError);
    Require(Is(_ZNK7WebCore11HTMLElement15contentEditableEv(b), "inherit"));
}

void TestDocumentStates() {
    const auto document = Parse(u"<body text=red>");
    Document* self = document.Get();
    const auto set = [&](auto* setter, std::u16string_view text) {
        const String value = WtfAbi::MakeString(text);
        setter(self, &value);
    };
    set(_ZN7WebCore8Document10setBgColorERKN3WTF6StringE, u"a");
    set(_ZN7WebCore8Document10setFgColorERKN3WTF6StringE, u"b");
    set(_ZN7WebCore8Document13setAlinkColorERKN3WTF6StringE, u"c");
    set(_ZN7WebCore8Document13setVlinkColorERKN3WTF6StringE, u"d");
    set(_ZN7WebCore8Document23setLinkColorForBindingsERKN3WTF6StringE, u"");
    Require(Has(Dom::BodyOf(*document), "text=b bgcolor=a alink=c vlink=d link="));
    Require(Is(_ZNK7WebCore8Document7bgColorEv(self)->string, "a") && Is(_ZNK7WebCore8Document10vlinkColorEv(self)->string, "d"));
    const String none;
    _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(self, &none);
    Require(Has(Dom::BodyOf(*document), "text=b alink=c vlink=d link=") && !_ZNK7WebCore8Document7bgColorEv(self)->string.impl);

    const AtomString direction = Atom("ltr");
    _ZN7WebCore8Document6setDirERKN3WTF10AtomStringE(self, &direction);
    Require(Has(Dom::DocumentElementOf(*document), "dir=ltr") && Is(_ZNK7WebCore8Document3dirEv(self)->string, "ltr"));

    const auto frames = Parse(u"<frameset id=f>");
    set(_ZN7WebCore8Document10setBgColorERKN3WTF6StringE, u"e");
    const String color = WtfAbi::MakeString(u"e");
    _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(frames.Get(), &color);
    Require(Has(ById(*frames, "f"), "id=f"));

    const auto empty = Dom::CreateDocument(true, {true, false}, WtfAbi::URL{});
    _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(empty.Get(), &color);
    _ZN7WebCore8Document6setDirERKN3WTF10AtomStringE(empty.Get(), &direction);
    const auto svg = CreateSvg(*empty, "svg");
    Dom::ParserAppendChild(*empty, *svg);
    _ZN7WebCore8Document6setDirERKN3WTF10AtomStringE(empty.Get(), &direction);
    Require(Has(svg.Get(), ""));
}

void TestIdsAndNames() {
    const auto document = Parse(u"<p id=a name=n></p><p id=b></p><p id=a></p><i>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    Element* second = Dom::NextElementSibling(*b);
    const auto named = [&](std::string_view name) {
        const AtomString atom = Atom(name);
        return _ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(&document->scope, &atom);
    };
    Require(Set(a, "id", "c") == NoError && FindById(*document, "c") == a && FindById(*document, "a") == second);
    Require(Set(b, "id", "a") == NoError && FindById(*document, "a") == b && !FindById(*document, "b"));
    Require(Remove(b, "id") && FindById(*document, "a") == second && Remove(second, "id") && !FindById(*document, "a"));
    Require(Set(a, "id", "c") == NoError && Set(a, "id", "") == NoError && !FindById(*document, "c") && !FindById(*document, ""));
    Require(Set(a, "id", "X") == NoError && FindById(*document, "X") == a && WtfAbi::EqualsLiteral(a->elementData->idForStyleResolution, "x"));
    const auto standard = Parse(u"<!doctype html><p id=a>");
    Element* paragraph = ById(*standard, "a");
    Require(Set(paragraph, "id", "X") == NoError && WtfAbi::EqualsLiteral(paragraph->elementData->idForStyleResolution, "X"));

    Require(named("n") == a && Set(b, "name", "n") == NoError && named("n") == a && Set(a, "name", "m") == NoError && named("n") == b && named("m") == a);
    Require(a->elementData->arraySizeAndFlags & ElementDataFlagHasNameAttribute);
    Require(Remove(a, "name") && !named("m") && !(a->elementData->arraySizeAndFlags & ElementDataFlagHasNameAttribute));

    const auto detached = CreateWith(*document, ElementName::HTML_b, NodeName::idAttr, WtfAbi::MakeString(u"d"));
    Require(Set(detached.Get(), "id", "e") == NoError && Set(detached.Get(), "name", "e") == NoError && !FindById(*document, "e") && !named("e"));
    Dom::ParserAppendChild(*b, *detached);
    Require(FindById(*document, "e") == detached.Get() && !FindById(*document, "d") && named("e") == detached.Get());
    Dom::ParserRemoveChild(*b, *detached);
    Require(!FindById(*document, "e") && !named("e"));
}

void TestPrefixedNames() {
    const auto document = Parse(u"<base id=base><form id=f></form><div id=holder><a>k</a></div><a id=k href=x></a><input id=i><svg><a id=s />");
    Element* holder = ById(*document, "holder");
    const Ref<Element> link(Dom::As<Element>(holder->firstChild));
    const auto set = [&](Element* element, std::string_view prefix, std::string_view name, std::string_view namespaceURI, std::string_view text) {
        const AttributeName qualifiedName(prefix, name, namespaceURI);
        const AtomString value = Atom(text);
        _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(element, &qualifiedName, &value);
    };
    const auto isUnknown = [&](std::string_view name) {
        const AtomString atom = Atom(name);
        return !FindById(*document, name) && !_ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(&document->scope, &atom);
    };
    const AtomString token = Atom("z");
    DOMTokenList* list = _ZN7WebCore7Element9classListEv(link.Get());
    Require(!_ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(list, &token));
    for (const std::string_view name : {"id", "name", "href", "class"}) set(link.Get(), "p", name, "", "z");
    Require(Has(link.Get(), "p:id=z p:name=z p:href=z p:class=z") && isUnknown("z") && !Dom::HasFlag(*link, NodeFlagIsLink));
    Require(!link->elementData->idForStyleResolution && !(link->elementData->arraySizeAndFlags & ElementDataFlagHasNameAttribute));
    Dom::ParserRemoveChild(*holder, *link);
    Dom::ParserAppendChild(*holder, *link);
    Require(isUnknown("z"));
    Require(Set(link.Get(), "href", "x") == NoError && Dom::HasFlag(*link, NodeFlagIsLink));
    Require(Remove(link.Get(), "p:href") && Dom::HasFlag(*link, NodeFlagIsLink) && Remove(link.Get(), "href") && !Dom::HasFlag(*link, NodeFlagIsLink));

    Require(!_ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(list, &token));
    set(ById(*document, "base"), "p", "href", "", "/none/");
    Require(AddressOf(ById(*document, "k")) == "http://host/dir/x");

    Element* input = ById(*document, "i");
    set(input, "p", "form", "", "f");
    Require(!Dom::FormOwnerOf(*input));
    Element* shape = ById(*document, "s");
    set(shape, "p", "href", XLink, "x");
    Require(Dom::HasFlag(*shape, NodeFlagIsLink));
}

void TestClassesAndLinks() {
    const auto document = Parse(u"<a id=a class='x y'></a><p id=p></p><svg><a id=s xlink:href=old />");
    Element* a = ById(*document, "a");
    DOMTokenList* list = _ZN7WebCore7Element9classListEv(a);
    const auto contains = [&](std::string_view text) {
        const AtomString token = Atom(text);
        return _ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(list, &token);
    };
    Require(contains("x") && Set(a, "class", "z") == NoError && contains("z") && !contains("x"));
    const String classes = WtfAbi::MakeString(u" b  c b");
    _ZN7WebCore12DOMTokenList8setValueERKN3WTF6StringE(list, &classes);
    Require(Has(a, "id=a class= b  c b") && _ZN7WebCore12DOMTokenList6tokensEv(list)->size == 2 && contains("c") && !contains("z"));
    const String none;
    _ZN7WebCore12DOMTokenList8setValueERKN3WTF6StringE(list, &none);
    Require(Has(a, "id=a") && !contains("b"));

    const auto isLink = [](const Element* element) { return Dom::HasFlag(*element, NodeFlagIsLink); };
    Require(!isLink(a) && Set(a, "href", "") == NoError && isLink(a) && Set(a, "href", "x") == NoError && isLink(a));
    Require(AddressOf(a) == "http://host/dir/x" && Remove(a, "href") && !isLink(a));
    Require(Set(a, XLink, "href", "x") == NoError && !isLink(a) && Set(ById(*document, "p"), "href", "x") == NoError && !isLink(ById(*document, "p")));
    Element* s = ById(*document, "s");
    Require(isLink(s) && Set(s, "href", "new") == NoError && Remove(s, "xlink:href") && isLink(s) && Remove(s, "href") && !isLink(s) && Set(s, XLink, "href", "") == NoError && isLink(s));
}

void TestDocumentAddresses() {
    const auto document = Parse(u"<base id=b><base id=c href=/other/><a id=a href=x></a><meta id=m><meta id=v name=viewport content='width=10'>");
    const auto address = [&] { return AddressOf(ById(*document, "a")); };
    Require(address() == "http://host/other/x");
    Require(Set(ById(*document, "b"), "href", "/first/") == NoError && address() == "http://host/first/x");
    Require(Remove(ById(*document, "b"), "href") && address() == "http://host/other/x" && Remove(ById(*document, "c"), "href") && address() == "http://host/dir/x");
    Require(Set(ById(*document, "c"), "target", "t") == NoError && Is(document->baseTarget, "t") && Set(ById(*document, "b"), "target", "s") == NoError && Is(document->baseTarget, "s"));

    Element* m = ById(*document, "m");
    const auto language = [&] { return _ZNK7WebCore7Element24computeInheritedLanguageEv(ById(*document, "a")).string; };
    Require(Set(m, "content", "de") == NoError && !language().impl && Set(m, "http-equiv", "content-language") == NoError && Is(language(), "de"));
    Require(Set(m, "content", "fr") == NoError && Is(language(), "fr") && Remove(m, "content") && Is(language(), "fr"));
    const auto width = [&] { return _ZNK7WebCore8Document17viewportArgumentsEv(document.Get()).width; };
    Require(width() == 10 && Set(ById(*document, "v"), "content", "width=20") == NoError && width() == 20 && Set(m, "content", "width=30") == NoError && width() == 20);
    Require(Set(m, "name", "viewport") == NoError && width() == 30);

    const auto detached = Create(*document, ElementName::HTML_base);
    Require(Set(detached.Get(), "href", "/none/") == NoError && address() == "http://host/dir/x");
    const auto viewport = Create(*document, ElementName::HTML_meta);
    Require(Set(viewport.Get(), "name", "viewport") == NoError && Set(viewport.Get(), "content", "width=40") == NoError && width() == 30);
}

void TestFormOwners() {
    const auto document = Parse(u"<form id=f><input id=i><fieldset id=s></fieldset></form><form id=g></form><p id=p></p><button id=b form=g></button><output id=o></output>");
    Element* f = ById(*document, "f");
    Element* g = ById(*document, "g");
    Element* input = ById(*document, "i");
    Element* button = ById(*document, "b");
    const auto owner = [](const Element* control) { return Dom::FormOwnerOf(*control); };
    Require(owner(input) == f && owner(button) == g && !owner(ById(*document, "o")));
    Require(Set(input, "form", "g") == NoError && owner(input) == g && _ZNK7WebCore15HTMLFormElement6lengthEv(g) == 2);
    Require(Set(input, "form", "missing") == NoError && !owner(input) && Set(ById(*document, "p"), "id", "missing") == NoError && !owner(input));
    Require(Set(g, "id", "h") == NoError && !owner(button) && Set(input, "form", "h") == NoError && owner(input) == g);
    Require(Set(f, "id", "g") == NoError && owner(button) == f && Remove(f, "id") && !owner(button));
    Require(Remove(input, "form") && owner(input) == f && Set(g, "id", "g") == NoError && owner(input) == f && owner(button) == g);
    Require(Remove(button, "form") && !owner(button) && Remove(g, "id") && Set(g, "id", "g") == NoError && !owner(button));

    Require(_ZNK7WebCore15HTMLFormElement6lengthEv(f) == 2 && Set(input, "type", "image") == NoError && _ZNK7WebCore15HTMLFormElement6lengthEv(f) == 1);
    Require(Set(input, "form", "later") == NoError && !owner(input) && Set(g, "id", "later") == NoError && owner(input) == g);
    Require(Set(input, "form", "f") == NoError && Set(f, "id", "f") == NoError && Dom::FormIdObserversOf(*document).size() == 1);
    const auto detached = Create(*document, ElementName::HTML_input);
    Require(Set(detached.Get(), "form", "later") == NoError && !owner(detached.Get()) && Dom::FormIdObserversOf(*document).size() == 1);
    Dom::ParserAppendChild(*f, *detached);
    Require(owner(detached.Get()) == g && Remove(detached.Get(), "form") && owner(detached.Get()) == f);
    Dom::ParserRemoveChild(*f, *detached);
    Require(!owner(detached.Get()));
}

void TestAttributeNodes() {
    const auto document = Parse(u"<p id=a title=x lang=de></p><p id=b title=y></p><svg><g id=g xlink:href=z viewBox=1 />");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    Element* g = ById(*document, "g");
    const Ref<Attr> title = NodeOf(a, "title");
    Require(Set(a, "title", "new") == NoError && Is(ValueOf(title), "new"));
    const AtomString next = Atom("next");
    _ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE(title.Get(), &next);
    Require(Has(a, "id=a title=next lang=de") && Is(ValueOf(title), "next"));
    Require(SetNode(a, title).node.Get() == title.Get() && SetNodeNS(a, title).node.Get() == title.Get());
    for (const NodeResult& result : {SetNode(b, title), SetNodeNS(b, title)}) Require(result.error == InUseAttributeError && !result.node);
    Require(RemoveNode(b, title).error == NotFoundError && title->element == a && Has(b, "id=b title=y"));

    Require(Remove(a, "title") && !title->element && Is(ValueOf(title), "next") && title->refCountAndParentBit == NodeRefCountIncrement && !Dom::HasFlag(*a, NodeFlagHasSyntheticAttrChildNodes));
    _ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE(title.Get(), &Dom::ValueOf(*b, NodeName::idAttr));
    Require(Is(ValueOf(title), "b") && RemoveNode(a, title).error == NotFoundError);

    NodeResult replaced = SetNode(b, title);
    Require(replaced.error == NoError && replaced.node && replaced.node.Get() != title.Get() && !replaced.node->element && Is(ValueOf(replaced.node), "y") && title->element == b && Has(b, "id=b title=b"));
    Require(replaced.node->name == title->name && NodeOf(b, "title").Get() == title.Get());
    replaced = SetNodeNS(b, replaced.node);
    Require(replaced.node.Get() == title.Get() && !title->element && Is(ValueOf(title), "b") && Has(b, "id=b title=y"));
    Require(!SetNode(a, title).node && Has(a, "id=a lang=de title=b"));
    NodeResult removed = RemoveNode(a, title);
    Require(removed.node.Get() == title.Get() && !title->element && Is(ValueOf(title), "b") && Has(a, "id=a lang=de"));
    Require(!SetNodeNS(a, title).node && !title->standaloneValue && Dom::HasFlag(*a, NodeFlagHasSyntheticAttrChildNodes) && Has(a, "id=a lang=de title=b") && FindById(*document, "a") == a);

    const Ref<Attr> link = NodeOf(g, "xlink:href");
    Require(TakeNode(g, "xlink:href").Get() == link.Get() && Has(g, "id=g viewBox=1") && Is(ValueOf(link), "z"));
    Require(Set(g, "href", "plain") == NoError && Set(g, XLink, "other:href", "w") == NoError && Has(g, "id=g viewBox=1 href=plain other:href=w"));
    replaced = SetNode(g, link);
    Require(replaced.node && replaced.node->name == link->name && Is(ValueOf(replaced.node), "plain") && Has(g, "id=g viewBox=1 other:href=z"));
    replaced = SetNodeNS(g, Ref<Attr>(replaced.node));
    Require(replaced.node.Get() == link.Get() && Has(g, "id=g viewBox=1 other:href=plain"));

    const Ref<Attr> box = TakeNode(g, "viewBox");
    Require(Set(a, "viewbox", "2") == NoError);
    const Ref<Attr> lowercase = NodeOf(a, "viewbox");
    replaced = SetNode(a, box);
    Require(replaced.node.Get() == lowercase.Get() && !lowercase->element && Is(ValueOf(replaced.node), "2") && Has(a, "id=a lang=de title=b viewBox=1"));
}

void TestNodesWithTheSameLocalName() {
    const auto document = Parse(u"<svg><g id=g href=1 xlink:href=2 /><g id=h href=1 xlink:href=2 /><g id=other xlink:href=3 />");
    Element* g = ById(*document, "g");
    const Ref<Attr> link = NodeOf(g, "xlink:href");
    const Ref<Attr> plain = NodeOf(g, "href");
    const NodeResult result = SetNode(g, plain);
    Require(result.node.Get() == link.Get() && !link->element && Is(ValueOf(link), "1") && plain->element == g && Has(g, "id=g href=1 xlink:href=2"));
    const Ref<Attr> second = NodeOf(g, "xlink:href");
    Require(second.Get() != link.Get() && Is(ValueOf(second), "2") && plain->refCountAndParentBit == 2 * NodeRefCountIncrement);

    Element* h = ById(*document, "h");
    const Ref<Attr> address = TakeNode(ById(*document, "other"), "xlink:href");
    Require(Is(ValueOf(SetNodeNS(h, address).node), "2") && Has(h, "id=h href=1 xlink:href=3") && RemoveNode(h, address).node && Has(h, "id=h href=1"));
    const NodeResult replaced(_ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE(_ZNK7WebCore7Element10attributesEv(h), address.Get()));
    Require(Is(ValueOf(replaced.node), "1") && Has(h, "id=h xlink:href=3"));
}

void TestAttributeMaps() {
    const auto document = Parse(u"<p id=a title=x name=n></p>");
    Element* a = ById(*document, "a");
    Require(Set(a, Xml, "xml:lang", "en") == NoError);
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(a);
    const auto remove = [&](std::string_view name) {
        const AtomString atom = Atom(name);
        return NodeResult(_ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE(map, &atom));
    };
    const auto removeNS = [&](std::string_view namespaceURI, std::string_view name) {
        const AtomString namespaceAtom = namespaceURI.empty() ? AtomString{} : Atom(namespaceURI);
        const AtomString atom = Atom(name);
        return NodeResult(_ZN7WebCore12NamedNodeMap17removeNamedItemNSERKN3WTF10AtomStringES4_(map, &namespaceAtom, &atom));
    };
    Require(remove("missing").error == NotFoundError && removeNS("", "lang").error == NotFoundError && removeNS("", "Title").error == NotFoundError);
    const NodeResult title = remove("TITLE");
    Require(title.node && !title.node->element && Is(ValueOf(title.node), "x") && title.node->treeScope == &document->scope && Has(a, "id=a name=n xml:lang=en"));
    const Ref<Attr> language = NodeOf(a, "xml:lang");
    Require(removeNS(Xml, "lang").node.Get() == language.Get() && Is(ValueOf(language), "en") && Has(a, "id=a name=n"));
    const NodeResult added(_ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE(map, title.node.Get()));
    Require(added.error == NoError && !added.node && Has(a, "id=a name=n title=x") && _ZNK7WebCore12NamedNodeMap6lengthEv(map) == 3);
    Require(remove("id").node && !FindById(*document, "a") && remove("name").node && remove("title").node.Get() == title.node.Get() && remove("title").error == NotFoundError);
    NamedNodeMap* empty = _ZNK7WebCore7Element10attributesEv(Dom::BodyOf(*document));
    const AtomString id = Atom("id");
    Require(NodeResult(_ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE(empty, &id)).error == NotFoundError);
}

bool IsMuted(const Element* media) {
    return _ZNK7WebCore16HTMLMediaElement5mutedEv(media);
}

void TestMutedMedia() {
    const auto document = Parse(u"<div id=d><video id=v></video><audio id=a muted></audio></div><p id=p>");
    Element* video = ById(*document, "v");
    Element* audio = ById(*document, "a");
    Require(Set(video, "muted", "") == NoError && Has(video, "id=v muted=") && !IsMuted(video));
    Require(Remove(audio, "muted") && Has(audio, "id=a") && IsMuted(audio));
    Element* parent = ById(*document, "p");
    for (Element* media : {video, audio}) {
        const Ref<Node> kept(media);
        Dom::ParserRemoveChild(*media->parentNode, *media);
        Require(IsMuted(media) == (media == audio));
        Dom::ParserAppendChild(*parent, *media);
        Require(IsMuted(media) == (media == audio));
    }

    for (const ElementName name : {ElementName::HTML_video, ElementName::HTML_audio}) {
        for (int round = 0; round < 8; ++round) {
            const bool isMuted = round % 2;
            const auto media = Create(*document, name);
            Require(!IsMuted(media.Get()) && Set(media.Get(), "muted", "x") == NoError && IsMuted(media.Get()) && Remove(media.Get(), "muted") && !IsMuted(media.Get()));
            if (isMuted) Set(media.Get(), "muted", "");
            const auto inner = Create(*document, ElementName::HTML_b);
            Dom::ParserAppendChild(*inner, *media);
            if (isMuted) Remove(media.Get(), "muted");
            else Set(media.Get(), "muted", "");
            Require(IsMuted(media.Get()) == isMuted);
            Dom::ParserAppendChild(*parent, *inner);
            Require(IsMuted(media.Get()) == isMuted);
            Dom::ParserRemoveChild(*parent, *inner);
        }
    }
}

void TestLifetimes() {
    const auto document = Parse(u"<p id=a title=x>");
    const auto other = Parse(u"<p id=b title=y>");
    Element* a = ById(*document, "a");
    Element* b = ById(*other, "b");
    const auto nodes = document->referencingNodeCount;
    const auto otherNodes = other->referencingNodeCount;
    Ref<Attr> title = TakeNode(b, "title");
    Require(other->referencingNodeCount == otherNodes + 1 && title->treeScope == &other->scope);
    Ref<Attr> old = SetNode(a, title).node;
    Require(old->treeScope == &document->scope && title->treeScope == &document->scope && title->element == a && document->referencingNodeCount == nodes + 2 && other->referencingNodeCount == otherNodes);
    Require(SetNodeNS(b, old).error == NoError && old->treeScope == &other->scope && Has(b, "id=b title=x") && Has(a, "id=a title=y"));

    const AtomString value = Atom("only in this test");
    const auto references = value.string.impl->refCount;
    const AttributeName name("p", "only-in-this-test", "urn:x");
    const auto nameReferences = name.name.Get()->m_refCount;
    for (int round = 0; round < 3; ++round) {
        _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(a, &name, &value);
        const Ref<Attr> node = NodeOf(a, "p:only-in-this-test");
        if (round) Require(RemoveNode(a, node).node.Get() == node.Get());
        else Require(Remove(a, "p:only-in-this-test"));
    }
    Require(value.string.impl->refCount == references && name.name.Get()->m_refCount == nameReferences);

    auto element = Create(*document, ElementName::HTML_b);
    Require(!SetNode(element.Get(), TakeNode(a, "title")).node && title->element == element.Get());
    element = nullptr;
    Require(!title->element && Is(ValueOf(title), "y") && document->referencingNodeCount == nodes + 1);
    title = nullptr;
    old = nullptr;
    Require(document->referencingNodeCount == nodes && other->referencingNodeCount == otherNodes + 1);
}

void TestPagesWithoutALoad() {
    const auto document = Parse(u"<title>t</title><body><img id=i alt=x><link id=l rel=stylesheet><form id=f></form><a id=a></a><input id=n type=image><script id=s></script><style id=c>p { color: red }</style>", {true, true}, u"https://host/");
    Require(Set(ById(*document, "i"), "alt", "y") == NoError && Set(ById(*document, "i"), "src", " ") == NoError && Has(ById(*document, "i"), "id=i alt=y src= "));
    Require(Set(ById(*document, "l"), "title", "x") == NoError && Set(ById(*document, "l"), "disabled", "") == NoError && Set(ById(*document, "l"), "href", "x.css") == NoError);
    Require(Set(ById(*document, "f"), "action", "https://other/") == NoError && Set(ById(*document, "f"), "action", "x") == NoError);
    Require(Set(ById(*document, "a"), "href", "http://other/") == NoError && Set(ById(*document, "a"), "onclick", "x()") == NoError && Set(ById(*document, "a"), "style", "color: red") == NoError);
    Require(Set(ById(*document, "n"), "type", "text") == NoError && Set(ById(*document, "n"), "src", "x.png") == NoError);
    Require(Set(ById(*document, "s"), "src", "x.js") == NoError && Set(ById(*document, "c"), "type", "text/css") == NoError);
    Require(Has(ById(*document, "a"), "id=a href=http://other/ onclick=x() style=color: red") && Has(ById(*document, "n"), "id=n type=text src=x.png"));
}

void TestLoadedPages() {
    const auto document = Parse(u"<img id=i alt=x><picture><source id=o><img></picture><link id=l rel=stylesheet><form id=f><input id=n type=image></form><a id=a href=x></a><script id=s></script><style id=c>p { color: red }</style><svg><use id=u>", PageWithEncoding(u"UTF-8"), u"https://host/");
    const auto set = [&](std::string_view id, std::string_view name, std::string_view value) { return Set(ById(*document, id), name, value) == NoError; };
    Require(set("i", "alt", "y") && set("i", "src", " ") && set("i", "class", "k") && Has(ById(*document, "i"), "id=i alt=y src=  class=k"));
    Require(set("o", "media", "print") && set("l", "title", "x") && set("l", "rel", "author") && set("l", "href", "x"));
    Require(set("f", "action", "https://other/") && set("f", "action", "x") && set("f", "action", "") && set("f", "target", "t"));
    Require(set("n", "type", "text") && set("n", "src", "x.png") && set("n", "value", "v") && Has(ById(*document, "n"), "id=n type=text src=x.png value=v"));
    Require(set("a", "href", "http://other/") && set("a", "style", "color: red") && set("a", "onclick", "x()") && set("s", "src", "x.js") && set("c", "type", "text/css") && set("u", "href", "#a"));
    Require(AddressOf(ById(*document, "a")) == "http://other/" && Remove(ById(*document, "a"), "style") && Has(ById(*document, "a"), "id=a href=http://other/ onclick=x()"));
    const Ref<Attr> address = TakeNode(ById(*document, "a"), "href");
    Require(!SetNode(ById(*document, "i"), address).node && Is(ValueOf(address), "http://other/") && Has(ById(*document, "i"), "id=i alt=y src=  class=k href=http://other/"));
    Require(set("f", "id", "g") && Set(ById(*document, "g"), "", "action", "x") == NoError && FindById(*document, "g") && !FindById(*document, "f"));
}

void TestInvalidPointers() {
    const auto document = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    const AtomString atom = Atom("title");
    const Ref<Attr> node = NodeOf(a, "id");
    auto* const unreadable = reinterpret_cast<Element*>(std::uintptr_t{8});
    for (Element* element : {static_cast<Element*>(nullptr), unreadable}) {
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(element, &atom, &atom); });
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element16setAttributeNodeERNS_4AttrE(element, node.Get()); });
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore11HTMLElement12setDraggableEb(element, true); });
    }
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(a, &atom, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(a, nullptr, &atom); });
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element16setAttributeNodeERNS_4AttrE(a, nullptr); });
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(document.Get(), nullptr); });
    Require(Has(a, "id=a") && node->element == a);
}

std::set<std::string> StopsOf(Document* document, Element* element, Attr* node, NamedNodeMap* map, DOMTokenList* classes) {
    const AtomString atom = Atom("title");
    const AttributeName name("", "title", "");
    std::set<std::string> names;
    const auto stop = [&](auto function, auto... arguments) {
        try {
            function(arguments...);
        } catch (const std::runtime_error& error) {
            names.insert(error.what());
        }
    };
    stop(_ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_, element, &atom, &atom);
    stop(_ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE, element, &name, &atom);
    stop(_ZN7WebCore7Element34setAttributeWithoutSynchronizationERKNS_13QualifiedNameERKN3WTF10AtomStringE, element, &name, &atom);
    stop(_ZN7WebCore7Element14setAttributeNSERKN3WTF10AtomStringES4_S4_, element, &atom, &atom, &atom);
    stop(_ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb, element, &name, true);
    stop(_ZN7WebCore7Element20setIntegralAttributeERKNS_13QualifiedNameEi, element, &name, 1);
    stop(_ZN7WebCore7Element28setUnsignedIntegralAttributeERKNS_13QualifiedNameEj, element, &name, 1u);
    stop(_ZN7WebCore7Element22setTabIndexForBindingsEi, element, 1);
    stop(_ZN7WebCore7Element9setPseudoERKN3WTF10AtomStringE, element, &atom);
    stop(_ZN7WebCore7Element15removeAttributeERKN3WTF10AtomStringE, element, &atom);
    stop(_ZN7WebCore7Element17removeAttributeNSERKN3WTF10AtomStringES4_, element, &atom, &atom);
    stop(_ZN7WebCore7Element16setAttributeNodeERNS_4AttrE, element, node);
    stop(_ZN7WebCore7Element18setAttributeNodeNSERNS_4AttrE, element, node);
    stop(_ZN7WebCore7Element19removeAttributeNodeERNS_4AttrE, element, node);
    stop(_ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE, node, &atom);
    stop(_ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE, map, node);
    stop(_ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE, map, &atom);
    stop(_ZN7WebCore12NamedNodeMap17removeNamedItemNSERKN3WTF10AtomStringES4_, map, &atom, &atom);
    stop(_ZN7WebCore12DOMTokenList8setValueERKN3WTF6StringE, classes, &atom.string);
    stop(_ZN7WebCore8Document6setDirERKN3WTF10AtomStringE, document, &atom);
    stop(_ZN7WebCore8Document10setBgColorERKN3WTF6StringE, document, &atom.string);
    stop(_ZN7WebCore8Document10setFgColorERKN3WTF6StringE, document, &atom.string);
    stop(_ZN7WebCore8Document13setAlinkColorERKN3WTF6StringE, document, &atom.string);
    stop(_ZN7WebCore8Document13setVlinkColorERKN3WTF6StringE, document, &atom.string);
    stop(_ZN7WebCore8Document23setLinkColorForBindingsERKN3WTF6StringE, document, &atom.string);
    stop(_ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE, element, &atom);
    stop(_ZN7WebCore11HTMLElement12setTranslateEb, element, true);
    stop(_ZN7WebCore11HTMLElement13setSpellcheckEb, element, true);
    stop(_ZN7WebCore11HTMLElement12setDraggableEb, element, true);
    stop(_ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE, element, &atom.string);
    return names;
}

void TestVersions() {
    const auto document = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    const Ref<Attr> node = NodeOf(a, "id");
    NamedNodeMap* map = _ZNK7WebCore7Element10attributesEv(a);
    DOMTokenList* classes = _ZN7WebCore7Element9classListEv(a);
    for (const std::uint32_t version : {1u, 0x03200001u, 0x05ffffffu, 0x09000000u, 0x11000001u}) {
        ProgramSdkVersion::Set(version);
        const std::set<std::string> names = StopsOf(document.Get(), a, node.Get(), map, classes);
        Require(names.size() == 30 && std::ranges::all_of(names, [](const std::string& name) { return name.ends_with(" not implemented"); }));
    }
    for (const std::uint32_t version : {0u, 0x08ffffffu, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(Set(a, "title", "x") == NoError && Has(a, "id=a title=x") && Remove(a, "title"));
    }
}

void Tests() {
    TestSettingAndRemoving();
    TestOwnValues();
    TestNames();
    TestNamespaces();
    TestValues();
    TestHtmlStates();
    TestDocumentStates();
    TestIdsAndNames();
    TestPrefixedNames();
    TestClassesAndLinks();
    TestDocumentAddresses();
    TestFormOwners();
    TestAttributeNodes();
    TestNodesWithTheSameLocalName();
    TestAttributeMaps();
    TestMutedMedia();
    TestLifetimes();
    TestPagesWithoutALoad();
    TestLoadedPages();
    TestInvalidPointers();
    TestVersions();
}

}

int main() {
    return RunTests(Tests);
}
