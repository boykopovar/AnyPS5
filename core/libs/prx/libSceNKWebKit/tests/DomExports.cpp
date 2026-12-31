#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/UserGestureIndicatorAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iterator>
#include <new>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace NKWebKit;
using WebCoreAbi::Element;
using WebCoreAbi::Node;
using WebCoreAbi::TreeScope;
using WtfAbi::AtomString;
using WtfAbi::String;
using WtfAbi::StringImpl;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "DOM export check failed at line %u\n", static_cast<unsigned>(location.line()));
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

bool Is(const AtomString* atom, std::string_view text) {
    return Is(atom->string.impl, text);
}

bool IsNull(const AtomString* atom) {
    return !atom->string.impl;
}

Element* ById(const Dom::Document& document, std::string_view id) {
    const AtomString atom = Atom(id);
    return _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document.scope, &atom);
}

Dom::Ref<Dom::Document> Parse(std::u16string_view text) {
    return Html::ParseDocument(text, false);
}

void TestTree() {
    const auto document = Parse(u"<!DOCTYPE html><body><div id=a>one<!--c--><br><p id=b>two</p></div><p id=d></p>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    Element* d = ById(*document, "d");
    Element* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(a && b && d && body && a->parentNode == body);

    Require(_ZNK7WebCore4Node16computeNodeIndexEv(a) == 0);
    Require(_ZNK7WebCore4Node16computeNodeIndexEv(b) == 3);
    Require(_ZNK7WebCore13ContainerNode15countChildNodesEv(a) == 4);
    Require(_ZNK7WebCore13ContainerNode15countChildNodesEv(d) == 0);

    Require(_ZNK7WebCore4Node14isDescendantOfERKS0_(b, a));
    Require(!_ZNK7WebCore4Node14isDescendantOfERKS0_(a, b));
    Require(!_ZNK7WebCore4Node14isDescendantOfERKS0_(a, a));
    Require(!_ZNK7WebCore4Node14isDescendantOfERKS0_(b, d));
    Require(_ZNK7WebCore4Node14isDescendantOfERKS0_(b, document.Get()));
    Require(!_ZNK7WebCore4Node14isDescendantOfERKS0_(document.Get(), document.Get()));
    Require(_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(a, a));
    Require(_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(a, b));
    Require(!_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(b, a));
    Require(!_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(a, nullptr));

    Require(_ZNK7WebCore4Node13ownerDocumentEv(a) == document.Get());
    Require(!_ZNK7WebCore4Node13ownerDocumentEv(document.Get()));
    Require(!_ZNK7WebCore4Node10shadowHostEv(a));

    Require(Is(_ZNK7WebCore4Node11textContentEb(a, false).impl, "onetwo"));
    Require(Is(_ZNK7WebCore4Node11textContentEb(a, true).impl, "one\ntwo"));
    Require(Is(_ZNK7WebCore4Node11textContentEb(d, false).impl, ""));
    Require(Is(_ZNK7WebCore4Node11textContentEb(a->firstChild->next, false).impl, "c"));
    Require(!_ZNK7WebCore4Node11textContentEb(document.Get(), false).impl);
}

void TestFinishedWalkersOnParsedTree() {
    const auto document = Parse(u"<body><div id=a>x<p id=b></p>y</div><p id=d><i id=e></i></p>");
    Element* a = ById(*document, "a");
    Element* d = ById(*document, "d");
    Element* e = ById(*document, "e");
    Require(_ZN7WebCore13NodeTraversal13deepLastChildERNS_4NodeE(document.Get()) == e);
    Require(_ZN7WebCore13NodeTraversal4lastERKNS_13ContainerNodeE(document.Get()) == e);
    Require(_ZN7WebCore13NodeTraversal19nextAncestorSiblingERKNS_4NodeE(a->firstChild) == d);
    Require(!_ZN7WebCore13NodeTraversal19nextAncestorSiblingERKNS_4NodeEPS2_(a->firstChild, a));
}

void TestTreeWalkerOnParsedTree() {
    const auto document = Parse(u"<!DOCTYPE html><body id=a>x<!--c--><p id=b><b id=d></b></p>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    WebCoreAbi::TreeWalker walker{};
    walker.root = document.Get();
    walker.current = document.Get();
    walker.whatToShow = 0xFFFFFFFFu;
    document->refCountAndParentBit += 2 * WebCoreAbi::NodeRefCountIncrement;
    const auto next = [&] {
        WebCoreAbi::ExceptionOrNode result{};
        _ZN7WebCore10TreeWalker8nextNodeEv(&result, &walker);
        Require(result.hasValue);
        return result.value;
    };
    for (Node* expected : {document->firstChild, static_cast<Node*>(Dom::DocumentElementOf(*document)), a->previous, static_cast<Node*>(a),
             a->firstChild, a->firstChild->next, static_cast<Node*>(b), b->firstChild, static_cast<Node*>(nullptr)}) Require(next() == expected);

    const AtomString id = Atom("only on the detached element");
    auto detached = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_div));
    {
        const Dom::NewAttribute attributes[] = {{Markup::NameForNode(Dom::NodeName::idAttr), id.string}};
        Dom::ParserSetAttributes(*detached, attributes);
    }
    _ZN7WebCore10TreeWalker14setCurrentNodeERNS_4NodeE(&walker, detached.Get());
    detached = nullptr;
    Require(id.string.impl->refCount > 2 && !next());
    walker.current->wrapper = &walker;
    const Node* const current = walker.current;
    const auto references = document->refCountAndParentBit;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore10TreeWalker14setCurrentNodeERNS_4NodeE(&walker, document.Get()); });
    Require(walker.current == current && document->refCountAndParentBit == references && current->refCountAndParentBit == WebCoreAbi::NodeRefCountIncrement);
    walker.current->wrapper = nullptr;
    _ZN7WebCore10TreeWalker14setCurrentNodeERNS_4NodeE(&walker, document.Get());
    Require(id.string.impl->refCount == 2);
    document->refCountAndParentBit -= 2 * WebCoreAbi::NodeRefCountIncrement;
}

void TestLinks() {
    const auto document = Parse(u"<body><a id=empty href=''></a><a id=none name=x></a><p id=paragraph href=x></p><link id=resource href=x>"
        u"<map><area id=area href=x><area id=plain></map><a id=colon xlink:href=x></a>"
        u"<svg><a id=shape href=x /><a id=old xlink:href=x /><a id=bare /><g id=group href=x /></svg>"
        u"<math id=math href=x><mi id=identifier href=x>i</mi></math><p><a href=x>1<p id=second>2");
    for (const char* id : {"empty", "area", "shape", "old"}) Require(Dom::HasFlag(*ById(*document, id), WebCoreAbi::NodeFlagIsLink));
    for (const char* id : {"none", "paragraph", "resource", "plain", "colon", "bare", "group", "math", "identifier"})
        Require(!Dom::HasFlag(*ById(*document, id), WebCoreAbi::NodeFlagIsLink));
    const Node* copy = ById(*document, "second")->firstChild;
    Require(Dom::HasElementName(*copy, Dom::ElementName::HTML_a) && Dom::HasFlag(*copy, WebCoreAbi::NodeFlagIsLink));
    const auto anchor = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_a));
    const Dom::NewAttribute attributes[] = {{Markup::NameForNode(Dom::NodeName::XLink_hrefAttr), WtfAbi::MakeString(u"x")}};
    Dom::ParserSetAttributes(*anchor, attributes);
    Require(!Dom::HasFlag(*anchor, WebCoreAbi::NodeFlagIsLink));

    const Dom::NewAttribute withoutValue[] = {{Markup::NameForNode(Dom::NodeName::hrefAttr), String()}};
    Dom::MergeAttributes(*ById(*document, "plain"), withoutValue);
    Dom::MergeAttributes(*ById(*document, "bare"), withoutValue);
    Require(!Dom::HasFlag(*ById(*document, "plain"), WebCoreAbi::NodeFlagIsLink) && !Dom::HasFlag(*ById(*document, "bare"), WebCoreAbi::NodeFlagIsLink));
}

void TestAttributesWithoutValue() {
    const auto document = Parse(u"<body title=x>");
    Element* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    const Dom::NewAttribute attributes[] = {
        {Markup::NameForNode(Dom::NodeName::nameAttr), String()}, {Markup::NameForNode(Dom::NodeName::idAttr), String()}, {Markup::NameForNode(Dom::NodeName::onwheelAttr), String()}};
    Dom::MergeAttributes(*body, attributes);
    Require(Dom::AttributesOf(*body).size() == 4 && !body->elementData->idForStyleResolution);
    Require(!(body->elementData->arraySizeAndFlags & WebCoreAbi::ElementDataFlagHasNameAttribute));
    Require(!Dom::UnsupportedStateOf(*document).hasWheelEventHandler);
}

void TestVirtualFunctions() {
    const auto document = Parse(u"<body>a<!--b-->");
    const auto functions = [](const Node& node) { return static_cast<const WebCoreAbi::NodeVtable*>(node.vtable); };
    Node* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Node* text = static_cast<Dom::ContainerNode*>(body)->firstChild;
    Require(functions(*document)->nodeType(document.Get()) == 9 && functions(*body)->nodeType(body) == 1);
    Require(functions(*text)->nodeType(text) == 3 && functions(*text->next)->nodeType(text->next) == 8);
    for (const std::size_t slot : {0u, 19u, 21u, 511u}) {
        std::string message;
        try {
            using Function = void (APS5_VABI*)();
            static_cast<const Function*>(body->vtable)[slot]();
        } catch (const std::runtime_error& error) {
            message = error.what();
        }
        Require(message == "WebCore::Node virtual function " + std::to_string(slot) + " not implemented");
    }
}

void TestPositions() {
    const auto document = Parse(u"<body><div id=a><p id=b></p><p id=c></p><p id=d></p></div>");
    const auto other = Parse(u"<p id=a>");
    Element* a = ById(*document, "a");
    Element* b = ById(*document, "b");
    Element* c = ById(*document, "c");
    Element* d = ById(*document, "d");
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(a, a) == 0);
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(a, b) == (4 | 16));
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(b, a) == (2 | 8));
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(b, c) == 4);
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(b, d) == 4);
    Require(_ZN7WebCore4Node23compareDocumentPositionERS0_(d, b) == 2);
    Element* detached = ById(*other, "a");
    const std::uint16_t forward = _ZN7WebCore4Node23compareDocumentPositionERS0_(a, detached);
    const std::uint16_t backward = _ZN7WebCore4Node23compareDocumentPositionERS0_(detached, a);
    Require((forward & 33) == 33 && (backward & 33) == 33 && ((forward ^ backward) == 6));
}

void TestEquality() {
    const auto document = Parse(u"<div id=x><p a=1 b=2>t<i></i></p><p b=2 a=1>t<i></i></p><p a=1>t<i></i></p><p a=1 b=2>u<i></i></p><p a=1 b=2>t<i></i>z</p><s a=1 b=2>t<i></i></s></div>");
    Element* container = ById(*document, "x");
    Node* first = container->firstChild;
    Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(first, first));
    Require(!_ZNK7WebCore4Node11isEqualNodeEPS0_(first, nullptr));
    Node* node = first->next;
    Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(first, node));
    for (node = node->next; node; node = node->next) Require(!_ZNK7WebCore4Node11isEqualNodeEPS0_(first, node));
    const auto left = Parse(u"<!DOCTYPE html PUBLIC 'a' 'b'>");
    const auto right = Parse(u"<!DOCTYPE html PUBLIC 'a' 'c'>");
    Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(left.Get(), left.Get()));
    Require(!_ZNK7WebCore4Node11isEqualNodeEPS0_(left.Get(), right.Get()));
}

void TestEqualityOfShapes() {
    constexpr std::u16string_view Shapes[] = {
        u"", u"<g/>", u"<g/><g/>", u"<g><g/></g>", u"<g/><g/><g/>", u"<g><g/></g><g/>", u"<g/><g><g/></g>", u"<g><g/><g/></g>", u"<g><g><g/></g></g>",
    };
    for (const std::u16string_view left : Shapes) {
        for (const std::u16string_view right : Shapes) {
            const auto alone = Parse(u"<svg id=a>" + std::u16string(left) + u"</svg>");
            const auto followed = Parse(u"<svg id=a>" + std::u16string(right) + u"</svg><b></b>");
            Element* first = ById(*alone, "a");
            Element* second = ById(*followed, "a");
            Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(first, second) == (left == right));
            Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(second, first) == (left == right));
        }
    }
}

void TestTextInsideTheNode() {
    const auto document = Parse(u"<div><p id=p>a<br>b</p>c</div>d");
    Element* p = ById(*document, "p");
    Require(Is(_ZNK7WebCore4Node11textContentEb(p, false).impl, "ab"));
    Require(Is(_ZNK7WebCore4Node11textContentEb(p, true).impl, "a\nb"));
    auto* lineBreak = static_cast<Dom::ContainerNode*>(p->firstChild->next);
    Dom::ParserAppendChild(*lineBreak, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"in")));
    Require(Is(_ZNK7WebCore4Node11textContentEb(p, false).impl, "ainb"));
    Require(Is(_ZNK7WebCore4Node11textContentEb(p, true).impl, "a\nb"));
}

void TestNamespaces() {
    const auto document = Parse(u"<p id=p>x</p><svg id=s xmlns:xlink=http://www.w3.org/1999/xlink xlink:href=u><g id=g></g></svg>");
    Element* p = ById(*document, "p");
    Element* g = ById(*document, "g");
    const AtomString none{String()};
    const AtomString empty = Atom("");
    const AtomString xlink = Atom("xlink");
    const AtomString html = Atom("http://www.w3.org/1999/xhtml");
    const AtomString svg = Atom("http://www.w3.org/2000/svg");
    const AtomString xlinkNamespace = Atom("http://www.w3.org/1999/xlink");
    Require(_ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(p, &html));
    Require(!_ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(p, &empty));
    Require(_ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(g, &svg));
    Require(Is(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(p->firstChild, &empty), "http://www.w3.org/1999/xhtml"));
    Require(Is(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(document.Get(), &none), "http://www.w3.org/1999/xhtml"));
    Require(Is(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(g, &xlink), "http://www.w3.org/1999/xlink"));
    Require(IsNull(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(p, &xlink)));
    const AtomString xml = Atom("xml");
    const AtomString xmlns = Atom("xmlns");
    Require(IsNull(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(p, &xml)));
    Require(IsNull(_ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(p, &xmlns)));
    Require(Is(_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(g, &xlinkNamespace), "xlink"));
    Require(IsNull(_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(p, &xlinkNamespace)));
    Require(IsNull(_ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(p, &empty)));
}

void TestCharacterData() {
    const auto document = Parse(u"<p id=p>abcdef</p>");
    auto* text = static_cast<WebCoreAbi::CharacterData*>(ById(*document, "p")->firstChild);
    Require(Is(_ZNK7WebCore4Text9wholeTextEv(text).impl, "abcdef"));
    const auto middle = _ZN7WebCore13CharacterData13substringDataEjj(text, 2, 3);
    Require(middle.hasValue && Is(middle.value.impl, "cde"));
    const auto end = _ZN7WebCore13CharacterData13substringDataEjj(text, 6, 9);
    Require(end.hasValue && Is(end.value.impl, ""));
    const auto outside = _ZN7WebCore13CharacterData13substringDataEjj(text, 7, 1);
    Require(!outside.hasValue && outside.exception.code == 0 && !outside.exception.message);

    const String tail = WtfAbi::MakeString(u"gh");
    _ZN7WebCore13CharacterData10appendDataERKN3WTF6StringE(text, &tail);
    Require(Is(text->data, "abcdefgh"));

    const String ins = WtfAbi::MakeString(u"XY");
    Require(_ZN7WebCore13CharacterData10insertDataEjRKN3WTF6StringE(text, 2, &ins).hasValue);
    Require(Is(text->data, "abXYcdefgh"));
    const auto badInsert = _ZN7WebCore13CharacterData10insertDataEjRKN3WTF6StringE(text, 11, &ins);
    Require(!badInsert.hasValue && badInsert.exception.code == 0 && Is(text->data, "abXYcdefgh"));

    Require(_ZN7WebCore13CharacterData10deleteDataEjj(text, 2, 2).hasValue);
    Require(Is(text->data, "abcdefgh"));
    Require(_ZN7WebCore13CharacterData10deleteDataEjj(text, 6, 999999u).hasValue);
    Require(Is(text->data, "abcdef"));
    const auto badDelete = _ZN7WebCore13CharacterData10deleteDataEjj(text, 7, 1);
    Require(!badDelete.hasValue && badDelete.exception.code == 0 && Is(text->data, "abcdef"));

    const String repl = WtfAbi::MakeString(u"123");
    Require(_ZN7WebCore13CharacterData11replaceDataEjjRKN3WTF6StringE(text, 1, 2, &repl).hasValue);
    Require(Is(text->data, "a123def"));
    Require(_ZN7WebCore13CharacterData11replaceDataEjjRKN3WTF6StringE(text, 4, 999999u, &tail).hasValue);
    Require(Is(text->data, "a123gh"));
    const auto badReplace = _ZN7WebCore13CharacterData11replaceDataEjjRKN3WTF6StringE(text, 7, 1, &repl);
    Require(!badReplace.hasValue && badReplace.exception.code == 0 && Is(text->data, "a123gh"));

    const String empty;
    _ZN7WebCore13CharacterData7setDataERKN3WTF6StringE(text, &empty);
    Require(Is(text->data, ""));
    const String fresh = WtfAbi::MakeString(u"ok");
    _ZN7WebCore13CharacterData7setDataERKN3WTF6StringE(text, &fresh);
    Require(Is(text->data, "ok"));

    bool threwNull = false;
    try {
        _ZN7WebCore13CharacterData7setDataERKN3WTF6StringE(nullptr, &fresh);
    } catch (const std::invalid_argument&) {
        threwNull = true;
    }
    Require(threwNull);

    const auto split = Html::ParseDocument(std::u16string(70000, u'x') + u"<i></i>y", false);
    Node* last = _ZNK7WebCore8Document4bodyEv(split.Get())->firstChild->next;
    Require(_ZNK7WebCore4Text9wholeTextEv(static_cast<WebCoreAbi::CharacterData*>(last)).impl->length == 70000);
}

void TestAttributes() {
    const auto document = Parse(u"<p id=p TITLE='x y' n=' 12z' m=-3 e></p><svg id=s viewbox='0 0' xlink:href=u></svg><b id=b1 a></b>");
    Element* p = ById(*document, "p");
    Element* s = ById(*document, "s");
    const AtomString none{String()};
    const AtomString title = Atom("title");
    const AtomString upperTitle = Atom("TITLE");
    const AtomString missing = Atom("q");
    const AtomString empty = Atom("e");
    Require(Is(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &title), "x y"));
    Require(Is(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &upperTitle), "x y"));
    Require(IsNull(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &missing)));
    Require(Is(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &empty), ""));
    Require(_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(p, &empty));
    Require(!_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(p, &missing));

    const AtomString viewBox = Atom("viewBox");
    const AtomString lowerViewBox = Atom("viewbox");
    const AtomString prefixedHref = Atom("xlink:href");
    const AtomString href = Atom("href");
    const AtomString xlinkNamespace = Atom("http://www.w3.org/1999/xlink");
    Require(_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(s, &viewBox));
    Require(!_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(s, &lowerViewBox));
    Require(Is(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(s, &prefixedHref), "u"));
    Require(!_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(s, &href));
    Require(Is(_ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_(s, &xlinkNamespace, &href), "u"));
    Require(IsNull(_ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_(s, &none, &href)));
    Require(_ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_(s, &xlinkNamespace, &href));
    Require(IsNull(_ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_(s, &xlinkNamespace, &none)));
    Require(!_ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_(p, &none, &none));
    Require(!_ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_(p, &xlinkNamespace, &href));

    const Markup::Name titleName(String(), title.string, String());
    const WebCore::QualifiedName titleArgument{titleName.Get()};
    Require(Is(_ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(p, &titleArgument), "x y"));
    Require(IsNull(_ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(s, &titleArgument)));
    Require(_ZNK7WebCore7Element12hasAttributeERKNS_13QualifiedNameE(p, &titleArgument));
    Require(!_ZNK7WebCore7Element12hasAttributeERKNS_13QualifiedNameE(s, &titleArgument));

    const Markup::Name nName(String(), WtfAbi::AtomFrom(std::string_view("n")), String());
    const Markup::Name mName(String(), WtfAbi::AtomFrom(std::string_view("m")), String());
    const WebCore::QualifiedName n{nName.Get()};
    const WebCore::QualifiedName m{mName.Get()};
    Require(_ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE(p, &n) == 12);
    Require(_ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE(p, &m) == -3);
    Require(_ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE(p, &titleArgument) == 0);
    Require(_ZNK7WebCore7Element28getUnsignedIntegralAttributeERKNS_13QualifiedNameE(p, &n) == 12);
    Require(_ZNK7WebCore7Element28getUnsignedIntegralAttributeERKNS_13QualifiedNameE(p, &m) == 0);

    Require(_ZNK7WebCore7Element13hasAttributesEv(p));
    Require(!_ZNK7WebCore7Element13hasAttributesEv(_ZNK7WebCore8Document4bodyEv(document.Get())));
    p->elementData->arraySizeAndFlags |= WebCoreAbi::ElementDataFlagStyleAttributeIsDirty;
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore7Element13hasAttributesEv(p); });
    Require(Is(_ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &title), "x y"));
    Require(Is(_ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(p, &titleArgument), "x y"));
    const AtomString upperStyle = Atom("STYLE");
    const Markup::Name styleName(String(), WtfAbi::AtomFrom(std::string_view("style")), String());
    const WebCore::QualifiedName styleArgument{styleName.Get()};
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(p, &upperStyle); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(p, &styleArgument); });
    p->elementData->arraySizeAndFlags &= ~WebCoreAbi::ElementDataFlagStyleAttributeIsDirty;
}

void TestScopes() {
    const auto document = Parse(u"<p id=a name=n>1</p><p id=a>2</p><p id=c name=n>3</p><template><p id=t></p></template>");
    const TreeScope* scope = &document->scope;
    const AtomString a = Atom("a");
    const AtomString n = Atom("n");
    const AtomString empty = Atom("");
    const AtomString t = Atom("t");
    Element* first = _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(scope, &a);
    Require(first && Is(static_cast<WebCoreAbi::CharacterData*>(first->firstChild)->data, "1"));
    Require(_ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(scope, &n) == first);
    Require(!_ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(scope, &a));
    Require(!_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(scope, &empty));
    const String notAnAtom = WtfAbi::MakeString(u"a");
    const String unknown = WtfAbi::MakeString(u"never an id");
    Require(_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(scope, &notAnAtom) == first);
    Require(!_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(scope, &unknown));

    Require(!_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(scope, &t));
    const auto* templateElement = static_cast<const WebCoreAbi::HTMLTemplateElement*>(ById(*document, "c")->next);
    const Dom::ContainerNode* content = Dom::TemplateContentIfExists(*templateElement);
    Element* inTemplate = _ZNK7WebCore16DocumentFragment14getElementByIdERKN3WTF10AtomStringE(content, &t);
    Require(inTemplate && inTemplate == content->firstChild);
    Require(!_ZNK7WebCore16DocumentFragment14getElementByIdERKN3WTF10AtomStringE(content, &a));
    Require(_ZNK7WebCore4Node13ownerDocumentEv(inTemplate) != document.Get());

    Require(_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(scope, first->firstChild) == first->firstChild);
    Require(!_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(scope, inTemplate));
    Require(!_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(scope, nullptr));
    Require(_ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(scope, first) == first);
}

void TestDocument() {
    const auto document = Parse(u"<!DOCTYPE html PUBLIC 'p' 's'><head></head><body></body>");
    const auto frames = Parse(u"<frameset></frameset>");
    const auto* doctype = _ZNK7WebCore8Document7doctypeEv(document.Get());
    Require(doctype && Is(doctype->name, "html") && Is(doctype->publicId, "p") && Is(doctype->systemId, "s"));
    Require(!_ZNK7WebCore8Document7doctypeEv(frames.Get()));
    Element* head = _ZN7WebCore8Document4headEv(document.Get());
    Element* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Require(Dom::HasElementName(*head, Dom::ElementName::HTML_head) && head->next == body);
    Require(_ZNK7WebCore8Document14bodyOrFramesetEv(document.Get()) == body);
    Require(!_ZNK7WebCore8Document4bodyEv(frames.Get()));
    Require(Dom::HasElementName(*_ZNK7WebCore8Document14bodyOrFramesetEv(frames.Get()), Dom::ElementName::HTML_frameset));
    Require(Is(_ZNK7WebCore8Document10compatModeEv(document.Get()).impl, "CSS1Compat"));
    Require(Is(_ZNK7WebCore8Document10compatModeEv(frames.Get()).impl, "BackCompat"));

    auto fragment = _ZN7WebCore8Document22createDocumentFragmentEv(document.Get());
    Require(fragment && fragment->refCountAndParentBit == 2 && Dom::TypeOf(*fragment) == Dom::NodeType::DocumentFragment);
    Require(_ZNK7WebCore4Node13ownerDocumentEv(fragment.Get()) == document.Get());
    const std::uint32_t nodesWithFragment = document->referencingNodeCount;
    _ZN7WebCore4Node14removedLastRefEv(fragment.Leak());
    Require(document->referencingNodeCount == nodesWithFragment - 1);

    const String data = WtfAbi::MakeString(u"a&b");
    const auto text = _ZN7WebCore8Document14createTextNodeERKN3WTF6StringE(document.Get(), &data);
    Require(Dom::TypeOf(*text) == Dom::NodeType::Text && text->data == data.impl && !text->parentNode);
    const String none;
    const auto comment = _ZN7WebCore8Document13createCommentERKN3WTF6StringE(document.Get(), &none);
    Require(Dom::TypeOf(*comment) == Dom::NodeType::Comment && comment->data == WtfAbi::EmptyStringImpl());
    Require(document->referencingNodeCount == nodesWithFragment + 1);
}

void TestElementState() {
    const auto document = Parse(u"<!DOCTYPE a><p id=p a=1>x</p><p id=twice a a></p>");
    const Element* p = ById(*document, "p");
    Require(!p->hasDuplicateAttribute && ById(*document, "twice")->hasDuplicateAttribute);
    Require(!p->weakPtrFactory && !document->weakPtrFactory && !p->rendererWithStyleFlags && !p->rareDataWithBitfields);
    Require(!(p->elementData->arraySizeAndFlags & WebCoreAbi::ElementDataFlagIsUnique) && p->elementData->arraySizeAndFlags >> WebCoreAbi::ElementDataFlagCount == 2);

    const auto merged = Parse(u"<body id=body a=1><body b=2 c=3>");
    const auto& data = static_cast<const WebCoreAbi::UniqueElementData&>(*ById(*merged, "body")->elementData);
    Require(data.arraySizeAndFlags & WebCoreAbi::ElementDataFlagIsUnique);
    Require(data.attributeVector.size == 4 && data.attributeVector.capacity == 4 && data.attributeVector.buffer == data.attributeVector.inlineBuffer);

    const auto elements = Parse(u"<command id=command><keygen id=keygen><b id=b></b><x id=x></x>");
    for (const std::string_view id : {"command", "keygen", "x"}) Require(Dom::HasFlag(*ById(*elements, id), WebCoreAbi::NodeFlagIsUnknownElement));
    for (const std::u16string_view name : {u"applet", u"attachment", u"bgsound", u"datalist", u"menuitem", u"model"})
        Require(Dom::HasFlag(*ById(*Parse(u"<" + std::u16string(name) + u" id=e>"), "e"), WebCoreAbi::NodeFlagIsUnknownElement));
    Require(!Dom::HasFlag(*ById(*elements, "b"), WebCoreAbi::NodeFlagIsUnknownElement));
    Require(!ById(*elements, "x")->rareDataWithBitfields && !elements->sawElementsInKnownNamespaces);
}

void TestCustomElementNames() {
    const auto isCandidate = [](std::u16string_view name) {
        const auto document = Parse(u"<" + std::u16string(name) + u" id=e>");
        const Element* element = ById(*document, "e");
        const bool isUnknown = Dom::HasFlag(*element, WebCoreAbi::NodeFlagIsUnknownElement);
        Require(element->rareDataWithBitfields == (isUnknown ? 0 : std::uint64_t{1} << 60));
        return !isUnknown;
    };
    for (const std::u16string_view name : {u"x-y", u"x-", u"x-y.z_0", u"X-Y", u"a-\u00b7", u"a-\u00c0", u"a-\u037f", u"a-\u200c", u"a-\u2040", u"a-\ufffd", u"a-\U00010000", u"a-\U000effff", u"font-faces"})
        Require(isCandidate(name));
    for (const std::u16string_view name : {u"xy", u"x:y-z", u"a-\u00b6", u"a-\u00d7", u"a-\u00f7", u"a-\u037e", u"a-\u2000", u"a-\u2041", u"a-\u2190", u"a-\u3000", u"a-\ufdd0", u"a-\ufffe", u"a-\U000f0000", u"a-\"",
             u"font-face", u"font-face-format", u"font-face-name", u"font-face-src", u"font-face-uri", u"missing-glyph", u"annotation-xml", u"color-profile"})
        Require(!isCandidate(name));

    const auto foreign = Parse(u"<svg id=s><x-y id=xs></x-y></svg><math id=m><x-y id=xm></x-y></math>");
    Require(foreign->sawElementsInKnownNamespaces);
    Require(Dom::HasFlag(*ById(*foreign, "xs"), WebCoreAbi::NodeFlagIsUnknownElement) && !ById(*foreign, "xs")->rareDataWithBitfields);
    constexpr std::uint32_t PlainElementFlags = WebCoreAbi::NodeFlagIsContainerNode | WebCoreAbi::NodeFlagIsElementNode | WebCoreAbi::NodeFlagIsConnected | WebCoreAbi::NodeFlagIsParsingChildrenFinished;
    for (const std::string_view id : {"m", "xm"}) Require(ById(*foreign, id)->nodeFlags == PlainElementFlags);
    Require(!Parse(u"<math></math><p>")->sawElementsInKnownNamespaces);
}

void TestForeignAttributes() {
    constexpr std::string_view Names[][2] = {{"xml", "base"}, {"xml", "lang"}, {"xml", "space"}, {"xlink", "href"}, {"", "id"}, {"", "viewBox"}};
    const auto document = Parse(u"<svg xml:base=a xml:lang=b xml:space=c xlink:href=d id=svg viewbox=e>");
    const auto attributes = Dom::AttributesOf(*ById(*document, "svg"));
    Require(attributes.size() == std::size(Names));
    for (std::size_t index = 0; index < std::size(Names); ++index) {
        const WebCore::QualifiedNameImpl& name = *attributes[index].name;
        const auto [prefix, localName] = Names[index];
        Require(prefix.empty() ? !name.m_prefix : Is(name.m_prefix, prefix));
        Require(Is(name.m_localName, localName) && !name.m_namespace == prefix.empty());
    }
}

WebCoreAbi::DefaultWeakPtrImpl* AttachWeakPointer(Node& node) {
    WebCoreAbi::DefaultWeakPtrImpl* pointer = Dom::CreateWeakPointer(node);
    Require(pointer->ptr == &node && pointer == node.weakPtrFactory && pointer->refCount == 2);
    return pointer;
}

void RequireRevoked(WebCoreAbi::DefaultWeakPtrImpl* pointer, std::source_location location = std::source_location::current()) {
    Require(!pointer->ptr && pointer->refCount == 1, location);
    WebCoreAbi::ReleaseWeakImpl(pointer);
}

void TestWeakPointers() {
    auto document = Parse(u"<div id=a><p id=b>x</p></div>");
    auto* const toDocument = AttachWeakPointer(*document);
    auto* const toChild = AttachWeakPointer(*ById(*document, "b"));
    auto* const toText = AttachWeakPointer(*Dom::FirstChild(*ById(*document, "b")));
    document = nullptr;
    RequireRevoked(toDocument);
    RequireRevoked(toChild);
    RequireRevoked(toText);

    const auto owner = Parse(u"");
    Node* fragment = _ZN7WebCore8Document22createDocumentFragmentEv(owner.Get()).Leak();
    auto* const toFragment = AttachWeakPointer(*fragment);
    fragment->nodeFlags |= WebCoreAbi::NodeFlagHasEventTargetData;
    RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(fragment); });
    Require(toFragment->ptr == fragment && toFragment->refCount == 2);
    fragment->nodeFlags &= ~WebCoreAbi::NodeFlagHasEventTargetData;
    _ZN7WebCore4Node14removedLastRefEv(fragment);
    RequireRevoked(toFragment);
}

void TestTemplateContentIsReleased() {
    constexpr std::string_view Id = "only in the template";
    const auto isAtom = [&] { return static_cast<bool>(WtfAbi::LookUpAtom({Id.data(), static_cast<unsigned>(Id.size()), true}).impl); };
    auto document = Parse(u"<template><p id='only in the template'></p></template>");
    Require(isAtom());
    document = nullptr;
    Require(!isAtom());
}

void TestStopsBeforeFreeing() {
    const auto document = Parse(u"");
    Node* node = _ZN7WebCore8Document22createDocumentFragmentEv(document.Get()).Leak();
    const auto requireStop = [&] {
        RequireThrows<std::runtime_error>([&] { _ZN7WebCore4Node14removedLastRefEv(node); });
        Require(node->refCountAndParentBit == WebCoreAbi::NodeRefCountIncrement && node->treeScope == &document->scope);
    };
    node->wrapper = node;
    requireStop();
    node->wrapper = nullptr;
    node->rendererWithStyleFlags = 0x1000;
    requireStop();
    node->rendererWithStyleFlags = 0;
    node->rareDataWithBitfields = 0x1000;
    requireStop();
    node->rareDataWithBitfields = 0;
    _ZN7WebCore4Node14removedLastRefEv(node);
}

void TestStopsBeforeMovingTemplates() {
    const auto document = Parse(u"<body>");
    const auto other = Parse(u"<div id=a><p id=b></p><template>x</template></div>");
    Dom::ContainerNode* body = _ZNK7WebCore8Document4bodyEv(document.Get());
    Element* a = ById(*other, "a");
    Element* b = ById(*other, "b");
    RequireThrows<std::runtime_error>([&] { Dom::ParserAppendChild(*body, *a); });
    Require(a->treeScope == &other->scope && b->treeScope == &other->scope && b->next->treeScope == &other->scope);
    Require(!body->firstChild && a->parentNode == _ZNK7WebCore8Document4bodyEv(other.Get()));
}

void TestElementsOutsideTheDocument() {
    const auto document = Dom::CreateDocument(true, {}, {});
    Require(!_ZNK7WebCore8Document4bodyEv(document.Get()) && !_ZNK7WebCore8Document14bodyOrFramesetEv(document.Get()));
    Require(!_ZN7WebCore8Document4headEv(document.Get()));

    const AtomString value = Atom("v");
    const auto element = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_div));
    const Dom::NewAttribute attributes[] = {
        {Markup::NameForNode(Dom::NodeName::idAttr), value.string},
        {Markup::NameForNode(Dom::NodeName::nameAttr), value.string},
    };
    Dom::ParserSetAttributes(*element, attributes);
    Require(!_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document->scope, &value));

    const auto prefixed = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_div));
    const Dom::NewAttribute emptyPrefix[] = {{Markup::Name(Atom("").string, Atom("x").string, String()), value.string}};
    Dom::ParserSetAttributes(*prefixed, emptyPrefix);
    const AtomString withColon = Atom(":x");
    const AtomString withoutColon = Atom("x");
    Require(_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(prefixed.Get(), &withColon));
    Require(!_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(prefixed.Get(), &withoutColon));

    const String literalName = _ZN3WTF14AtomStringImpl10addLiteralEPKcj("literalname", 11);
    const Dom::NewAttribute literal[] = {{Markup::Name(Atom("pre").string, literalName, String()), value.string}};
    const auto withLiteral = Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_div));
    Dom::ParserSetAttributes(*withLiteral, literal);
    const AtomString qualified{_ZN3WTF14AtomStringImpl10addLiteralEPKcj("pre:literalname and more", 15)};
    Require(_ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(withLiteral.Get(), &qualified));

    Require(!_ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(&document->scope, &value));

    Dom::ParserAppendChild(*document, *element);
    Dom::ParserAppendChild(*element, *Dom::CreateElement(*document, Markup::NameForNode(Dom::ElementName::HTML_body)));
    Require(!_ZNK7WebCore8Document4bodyEv(document.Get()) && !_ZNK7WebCore8Document14bodyOrFramesetEv(document.Get()));
    Require(_ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(&document->scope, &value) == element.Get());
}

Dom::Ref<Dom::Element> DeepTree(Dom::Document& document, const String& innermostText) {
    const Markup::Name& name = Markup::NameForNode(Dom::ElementName::HTML_div);
    const auto root = Dom::CreateElement(document, name);
    Dom::ContainerNode* parent = root.Get();
    for (int depth = 0; depth < 200000; ++depth) {
        const auto child = Dom::CreateElement(document, name);
        Dom::ParserAppendChild(*parent, *child);
        parent = child.Get();
    }
    Dom::ParserAppendChild(*parent, *Dom::CreateTextNode(document, innermostText));
    return root;
}

void TestDeepTrees() {
    const auto document = Parse(u"<body>");
    const auto first = DeepTree(*document, WtfAbi::MakeString(u"x"));
    const auto second = DeepTree(*document, WtfAbi::MakeString(u"x"));
    const auto third = DeepTree(*document, WtfAbi::MakeString(u"y"));
    Require(_ZNK7WebCore4Node11isEqualNodeEPS0_(first.Get(), second.Get()));
    Require(!_ZNK7WebCore4Node11isEqualNodeEPS0_(first.Get(), third.Get()));
    Require(Is(_ZNK7WebCore4Node11textContentEb(first.Get(), true).impl, "x"));
    Dom::ParserAppendChild(*_ZNK7WebCore8Document4bodyEv(document.Get()), *third);
}

void TestInvalidPointers() {
    RequireThrows<std::invalid_argument>([] { _ZNK7WebCore4Node16computeNodeIndexEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK7WebCore8Document4bodyEv(nullptr); });
    RequireThrows<std::invalid_argument>([] { _ZNK7WebCore4Node11textContentEb(reinterpret_cast<const Node*>(std::uintptr_t{8}), false); });
    const Node foreign{};
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore4Node11textContentEb(&foreign, false); });
}

void TestOtherWebKits() {
    const auto document = Parse(u"<p id=a>");
    const Element* a = ById(*document, "a");
    for (const std::uint32_t version : {1u, 0x03200001u, 0x05ffffffu, 0x09000000u, 0xffffffffu}) {
        ProgramSdkVersion::Set(version);
        RequireThrows<std::runtime_error>([&] { _ZNK7WebCore4Node11isEqualNodeEPS0_(a, nullptr); });
        RequireThrows<std::runtime_error>([&] { ById(*document, "a"); });
        RequireThrows<std::runtime_error>([&] { _ZNK7WebCore8Document4bodyEv(document.Get()); });
    }
    for (const std::uint32_t version : {0x08ffffffu, 0u, 0x06000000u}) {
        ProgramSdkVersion::Set(version);
        Require(ById(*document, "a") == a);
    }
}

}

int main() {
    try {
        ProgramSdkVersion::Set(0x06000000u);
        TestTree();
        TestFinishedWalkersOnParsedTree();
        TestLinks();
        TestAttributesWithoutValue();
        TestVirtualFunctions();
        TestTreeWalkerOnParsedTree();
        TestPositions();
        TestEquality();
        TestEqualityOfShapes();
        TestTextInsideTheNode();
        TestNamespaces();
        TestCharacterData();
        TestAttributes();
        TestScopes();
        TestDocument();
        TestElementState();
        TestCustomElementNames();
        TestForeignAttributes();
        TestWeakPointers();
        TestTemplateContentIsReleased();
        TestStopsBeforeFreeing();
        TestStopsBeforeMovingTemplates();
        TestElementsOutsideTheDocument();
        TestDeepTrees();
        TestInvalidPointers();
        TestOtherWebKits();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    return 0;
}
