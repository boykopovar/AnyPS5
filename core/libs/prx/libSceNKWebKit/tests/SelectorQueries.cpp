#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"
#include "prx/libSceNKWebKit/tests/HeapUse.hpp"

#include "prx/libSceNKWebKit/include/SelectorQueryExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;

enum Page { Structure, Quirks, Controls, Forms, Editing, Languages, EmptyIds, QuirkyEmptyIds };

constexpr std::string_view Pages[] = {
    {
        "<!DOCTYPE html><html id=html lang=en><head id=head></head><body id=body class='a b'><div id=r class='a c'><p id=p1 class=a title=x>1</p>"
        "<p id=p2 class='b a' title='x y'>2<span id=s1 class=A></span></p><!---->t<span id=s2></span><ul id=u><li id=l1 class=a>1<li id=l2>2"
        "<li id=l3 class=a>3<li id=l4 class=b>4<li id=l5>5</ul><DIV ID=Up DATA-X=Y lang=fr-CA dir=LTR><b id=b1><i id=i1><b id=b2></b></i></b></DIV></div>"
        "<p id=e1></p><p id=e2> </p><p id=e3><!----></p><a id=a1 href=x></a><a id=a2></a><svg id=v><linearGradient id=g viewBox=1 dir=LTR></linearGradient>"
        "</svg></body></html>"
    },
    {
        "<p id=P1 class=A><b id=b class=a></b></p>"
    },
    {
        "<!DOCTYPE html><body id=body><input id=t1><input id=t2 type=TEXT value=v placeholder=p required>"
        "<input id=t3 type=email placeholder=p required value=' '><input id=t4 type=password placeholder='\n' readonly required>"
        "<input id=t5 type=foo placeholder=p disabled><input id=c1 type=checkbox><input id=c2 type=CheckBox checked required>"
        "<input id=c3 type=checkbox required placeholder=p><input id=h type=hidden required checked><input id=g1 type=range required>"
        "<input id=g2 type=number min=1 readonly><input id=n type=number><input id=f1 type=file required><input id=b1 type=button>"
        "<input id=b2 type=reset required><input id=b3 type=image><input id=b4 type=submit required><button id=k1></button><button id=k2 type=reset></button>"
        "<button id=k3 type=foo disabled></button><textarea id=x1 required></textarea><textarea id=x2 required placeholder=p>\n\n</textarea>"
        "<textarea id=x3 readonly placeholder=p></textarea><select id=s1><optgroup id=og1 disabled><option id=o1></option></optgroup><optgroup id=og2>"
        "<option id=o2 disabled></option><option id=o3></option></optgroup></select><select id=s2 disabled></select><option id=o4 selected></option>"
        "<option id=o5></option><output id=out></output><progress id=pr1></progress><progress id=pr2 value=1></progress><dialog id=dl open></dialog></body>"
    },
    {
        "<!DOCTYPE html><body id=body><form id=f1><fieldset id=s1 disabled><p id=p1><input id=i1></p><legend id=l1><input id=i2><fieldset id=s2><legend id=l2>"
        "</legend><button id=k1></button></fieldset></legend><legend id=l3><input id=i3 required></legend></fieldset><button id=k2></button>"
        "<input id=k3 type=submit></form><form id=f2><button id=k8 type=reset></button><fieldset id=s3><input id=i4 required></fieldset>"
        "<input id=k4 type=submit disabled><input id=k5 type=image></form><form id=f3><input id=r1 type=radio name=a checked>"
        "<input id=r2 type=radio name=a required><input id=r3 type=radio name=b required><input id=r4 type=radio name=b><input id=r5 type=radio required>"
        "<input id=r6 type=radio></form><input id=r7 type=radio name=a><input id=r8 type=radio name=b checked><button id=k6></button><button id=k7 form=f3>"
        "</button></body>"
    },
    {
        "<!DOCTYPE html><body id=body><div id=a contenteditable><p id=b><b id=c contenteditable=FALSE><i id=d></i></b><svg id=s></svg>"
        "<input id=i type=checkbox></p></div><div id=e contenteditable=plaintext-only><p id=f contenteditable=foo></p></div><div id=g contenteditable=foo>"
        "</div></body>"
    },
    {
        "<!DOCTYPE html><html id=html><head id=head><meta id=m http-equiv=Content-Language content=it></head><body id=body><p id=a lang=de-Latn-DE-1996>"
        "<b id=b></b></p><p id=c lang></p><p id=d lang=en-US><i id=e></i></p><svg id=s xml:lang=fr lang=ru></svg><p id=f lang=de-x-DE></p></body></html>"
    },
    {
        "<!DOCTYPE html PUBLIC '-//W3C//DTD XHTML 1.0 Transitional//EN'><html id=html><head id=head></head><body id=body><div id='' class=a><b id=''></b></div><i id></i><u class=''></u></body>"
    },
    {
        "<html id=html><head id=head></head><body id=body><b id=''></b></body>"
    },
};

struct Row {
    Page page;
    std::string_view selector;
    std::string_view found;
};

constexpr Row Rows[] = {
    {Structure, "*", "html head body r p1 p2 s1 s2 u l1 l2 l3 l4 l5 Up b1 i1 b2 e1 e2 e3 a1 a2 v g"},
    {Structure, "p", "p1 p2 e1 e2 e3"},
    {Structure, "DIV", "r Up"},
    {Structure, "linearGradient", "g"},
    {Structure, "lineargradient", ""},
    {Structure, ".a", "body r p1 p2 l1 l3"},
    {Structure, ".A", "s1"},
    {Structure, ".a.b", "body p2"},
    {Structure, "#p1", "p1"},
    {Structure, "#P1", ""},
    {Structure, "p, li", "p1 p2 l1 l2 l3 l4 l5 e1 e2 e3"},
    {Structure, "div > p", "p1 p2"},
    {Structure, "div p", "p1 p2"},
    {Structure, "body > p", "e1 e2 e3"},
    {Structure, "body > div > ul > li", "l1 l2 l3 l4 l5"},
    {Structure, ".a .a", "r p1 p2 l1 l3"},
    {Structure, "p + p", "p2 e2 e3"},
    {Structure, "p ~ span", "s2"},
    {Structure, "li + li + li", "l3 l4 l5"},
    {Structure, "#p1 ~ #u > li", "l1 l2 l3 l4 l5"},
    {Structure, "html > body > div p span", "s1"},
    {Structure, "div b i b", "b2"},
    {Structure, "b b", "b2"},
    {Structure, "[title]", "p1 p2"},
    {Structure, "[title=x]", "p1"},
    {Structure, "[title~=y]", "p2"},
    {Structure, "[title~='x y']", ""},
    {Structure, "[title~='']", ""},
    {Structure, "[title^=x]", "p1 p2"},
    {Structure, "[title^='']", ""},
    {Structure, "[title$=y]", "p2"},
    {Structure, "[title$=x]", "p1"},
    {Structure, "[title*=' ']", "p2"},
    {Structure, "[lang|=fr]", "Up"},
    {Structure, "[lang|=f]", ""},
    {Structure, "[data-x=y]", ""},
    {Structure, "[data-x=y i]", "Up"},
    {Structure, "[dir=ltr]", "Up"},
    {Structure, "[viewBox]", "g"},
    {Structure, "[viewbox]", ""},
    {Structure, "[*|id=p1]", "p1"},
    {Structure, "[|id=p1]", "p1"},
    {Structure, "|p", ""},
    {Structure, "|*", ""},
    {Structure, "*|p", "p1 p2 e1 e2 e3"},
    {Structure, "foo|p", "!"},
    {Structure, ":not(foo|p)", "!"},
    {Structure, "[foo|id]", "!"},
    {Structure, ":first-child", "head r p1 s1 l1 b1 i1 b2 g"},
    {Structure, ":last-child", "body s1 l5 Up b1 i1 b2 v g"},
    {Structure, ":only-child", "s1 b1 i1 b2 g"},
    {Structure, "p:first-of-type", "p1 e1"},
    {Structure, "p:last-of-type", "p2 e3"},
    {Structure, ":only-of-type", "head body r s1 s2 u Up b1 i1 b2 v g"},
    {Structure, ":nth-child(2n+1)", "head r p1 s1 s2 l1 l3 l5 Up b1 i1 b2 e2 a1 v g"},
    {Structure, "li:nth-child(-n+2)", "l1 l2"},
    {Structure, "li:nth-last-child(2)", "l4"},
    {Structure, "p:nth-of-type(2)", "p2 e2"},
    {Structure, "p:nth-last-of-type(1)", "p2 e3"},
    {Structure, ":nth-child(2 of .a)", "p2 l3"},
    {Structure, ":nth-last-child(1 of .a, .b)", "body r p2 l4"},
    {Structure, ":empty", "head s1 s2 b2 e1 e3 a1 a2 g"},
    {Structure, ":root", "html"},
    {Structure, ":scope", "html"},
    {Structure, ":scope > body", "body"},
    {Structure, ":not(p, li, b)", "html head body r s1 s2 u Up i1 a1 a2 v g"},
    {Structure, ":not(div p)", "html head body r s1 s2 u l1 l2 l3 l4 l5 Up b1 i1 b2 e1 e2 e3 a1 a2 v g"},
    {Structure, ":is(p, ul > li)", "p1 p2 l1 l2 l3 l4 l5 e1 e2 e3"},
    {Structure, ":is(p, !)", "p1 p2 e1 e2 e3"},
    {Structure, ":where(.b) > div", "r"},
    {Structure, ":-webkit-any(p, i)", "p1 p2 i1 e1 e2 e3"},
    {Structure, ":has(b)", "html body r Up b1 i1"},
    {Structure, ":has(> b)", "Up i1"},
    {Structure, ":has(+ p)", "r p1 e1 e2"},
    {Structure, ":has(~ span)", "p1 p2"},
    {Structure, ":has(~ ul li:last-child)", "p1 p2 s2"},
    {Structure, ":has(+ ul > li)", "s2"},
    {Structure, ":has(> ul > li + li)", "r"},
    {Structure, ":has(:scope b)", "html body r Up b1 i1"},
    {Structure, ":any-link", "a1"},
    {Structure, ":link", "a1"},
    {Structure, ":visited", ""},
    {Structure, ":defined", "html head body r p1 p2 s1 s2 u l1 l2 l3 l4 l5 Up b1 i1 b2 e1 e2 e3 a1 a2 v g"},
    {Structure, ":hover", ""},
    {Structure, ":focus", ""},
    {Structure, ":target", ""},
    {Structure, ":host", ""},
    {Structure, "", "!"},
    {Structure, "p::before", ""},
    {Structure, "::before, #p1", "p1"},
    {Structure, "p:hover::before", ""},
    {Structure, "p::-webkit-foo", "!"},
    {Structure, "::-webkit-input-placeholder", "!"},
    {Structure, "::placeholder", "!"},
    {Structure, "p, p::-webkit-foo", "!"},
    {Structure, "::-webkit-scrollbar, p", "p1 p2 e1 e2 e3"},
    {Structure, ":dir(ltr)", ""},
    {Structure, ":window-inactive", ""},
    {Structure, ":fullscreen", "!"},
    {Structure, "!", "!"},
    {Structure, "p >", "!"},
    {Structure, "p:foo", "!"},
    {Quirks, "#p1", "P1"},
    {Quirks, "#P1", "P1"},
    {Quirks, ".a", "P1 b"},
    {Quirks, ".A", "P1 b"},
    {Quirks, "p.a > b", "b"},
    {Quirks, "[id=p1]", ""},
    {Quirks, "[class=a]", "b"},
    {Controls, "#o4:checked, #o5:checked, input:checked", "c2 o4"},
    {Controls, ":indeterminate", "pr1"},
    {Controls, ":default", "c2 o4"},
    {Controls, ":enabled", "t1 t2 t3 t4 c1 c2 c3 h g1 g2 n f1 b1 b2 b3 b4 k1 k2 x1 x2 x3 s1 og2 o3 o4 o5"},
    {Controls, ":disabled", "t5 k3 og1 o1 o2 s2"},
    {Controls, ":required", "t2 t3 t4 c2 c3 f1 x1 x2"},
    {Controls, ":optional", "t1 t5 c1 h g1 g2 n b1 b2 b3 b4 k1 k2 k3 x3 s1 s2"},
    {Controls, ":read-only", "html head body t4 t5 c1 c2 c3 h g1 g2 f1 b1 b2 b3 b4 k1 k2 k3 x3 s1 og1 o1 og2 o2 o3 s2 o4 o5 out pr1 pr2 dl"},
    {Controls, ":read-write", "t1 t2 t3 n x1 x2"},
    {Controls, ":placeholder-shown", "t3 t5 x3"},
    {Controls, ":out-of-range", ""},
    {Forms, ":enabled", "i2 s2 k1 k2 k3 k8 s3 i4 k5 r1 r2 r3 r4 r5 r6 r7 r8 k6 k7"},
    {Forms, ":disabled", "s1 i1 i3 k4"},
    {Forms, ":default", "k1 k5 r1 r8 k7"},
    {Forms, ":checked", "r1 r8"},
    {Forms, ":indeterminate", "r3 r4 r5 r6 r7"},
    {Forms, ":valid", "f1 s1 i2 s2 k1 k2 k3 r1 r2 r5 r6 r7 r8 k6 k7"},
    {Forms, ":invalid", "f2 s3 i4 f3 r3 r4"},
    {Editing, ":read-write", "a b e f"},
    {Editing, ":read-only", "html head body c d s i g"},
    {Languages, ":lang(de)", "a b f"},
    {Languages, ":lang(\"de-DE\")", "a b"},
    {Languages, ":lang(\"de-Latn-DE\")", "a b"},
    {Languages, ":lang(\"*-DE\")", "a b"},
    {Languages, ":lang(DE-latn)", "a b"},
    {Languages, ":lang(it)", "html head m body"},
    {Languages, ":lang(en)", "d e"},
    {Languages, ":lang(\"en-US\")", "d e"},
    {Languages, ":lang(\"en-\")", ""},
    {Languages, ":lang(fr)", "s"},
    {Languages, ":lang(ru)", ""},
    {Languages, ":lang(\"*\")", "html head m body a b d e s f"},
    {Languages, ":lang(\"\")", ""},
    {Languages, ":lang(\"de-latn-de-1996-x\", en)", "d e"},
    {Languages, ":lang(fr, en)", "d e s"},
    {EmptyIds, "[id=\"\"]", ""},
    {EmptyIds, "b[id=\"\"]", ""},
    {EmptyIds, ".a[id=\"\"]", ""},
    {EmptyIds, "#body [id=\"\"]", ""},
    {EmptyIds, ":scope [id=\"\"]", ""},
    {EmptyIds, ":not(:root) > [id=\"\"]", ""},
    {EmptyIds, "[id=\"\"].a", ""},
    {EmptyIds, "[id='' s]", "!"},
    {EmptyIds, "[id=\"\"], u", "div b i u"},
    {EmptyIds, "[id=\"\"] > b", "b"},
    {EmptyIds, ":is([id=\"\"])", "div b i"},
    {EmptyIds, "[id=\"\" i]", "div b i"},
    {EmptyIds, "[*|id=\"\"]", "div b i"},
    {EmptyIds, "[|id=\"\"]", "div b i"},
    {EmptyIds, "[ID=\"\"]", "div b i"},
    {EmptyIds, "[class=\"\"]", "u"},
    {EmptyIds, "[id=\"\"] ~ u", "u"},
    {EmptyIds, ":not([id=\"\"])", "html head body u"},
    {EmptyIds, "[id=body]", "body"},
    {QuirkyEmptyIds, "[id=\"\"]", "b"},
};

constexpr std::string_view SyntaxFailure = "!";
constexpr std::string_view Stopped = "stop";
constexpr std::int32_t SyntaxError = 9;

String StringOf(std::string_view text) { return WtfAbi::MakeString(std::u16string(text.begin(), text.end())); }

Ref<Document> Load(std::string_view text, const Dom::ParserEnvironment& environment = {true, false}, std::u16string_view address = u"http://host/dir/page.html") {
    return Parse(std::u16string(text.begin(), text.end()), environment, address);
}

std::string IdOf(const Node* node) {
    if (!node) return "none";
    const auto& element = static_cast<const Element&>(*node);
    const StringImpl* id = Dom::AttributeValue(element, NodeName::idAttr);
    const std::u16string text = Dom::UnitsOf(id && id->length ? id : element.tagName->m_localName);
    return std::string(text.begin(), text.end());
}

template <typename TQuery, typename TRead>
std::string Ask(TQuery* query, auto& root, std::string_view selector, TRead read) {
    const String text = StringOf(selector);
    try {
        const auto result = query(&root, &text);
        if (result.hasValue) return read(result.value);
        Require(result.exception.code == SyntaxError && !result.exception.message);
        return std::string(SyntaxFailure);
    } catch (const std::runtime_error&) {
        return std::string(Stopped);
    }
}

std::string All(ContainerNode& root, std::string_view selector) {
    return Ask(_ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE, root, selector, [](StaticNodeList* list) {
        std::string found;
        for (std::uint32_t index = 0; index < list->vtable->length(list); ++index) found += (index ? " " : "") + IdOf(list->vtable->item(list, index));
        list->vtable->destroyAndFree(list);
        return found;
    });
}

std::string First(ContainerNode& root, std::string_view selector) {
    return Ask(_ZN7WebCore13ContainerNode13querySelectorERKN3WTF6StringE, root, selector, IdOf);
}

std::string Closest(Element& element, std::string_view selector) {
    return Ask(_ZN7WebCore7Element7closestERKN3WTF6StringE, element, selector, IdOf);
}

std::string Matches(Element& element, std::string_view selector) {
    return Ask(_ZN7WebCore7Element7matchesERKN3WTF6StringE, element, selector, [](bool isMatched) -> std::string { return isMatched ? "yes" : "no"; });
}

void TestRows() {
    int failures = 0;
    for (std::size_t page = 0; page < std::size(Pages); ++page) {
        const auto document = Load(Pages[page]);
        for (const Row& row : Rows) {
            if (row.page != static_cast<Page>(page)) continue;
            const std::string found = All(*document, row.selector);
            const std::string first = found.empty() ? "none" : found.substr(0, found.find(' '));
            if (found == row.found && First(*document, row.selector) == first) continue;
            ++failures;
            std::fprintf(stderr, "Page %zu, %s: found %s\n", page, std::string(row.selector).c_str(), found.c_str());
        }
    }
    Require(!failures);
}

void TestScope() {
    const auto document = Load(Pages[Structure]);
    Element& list = *ById(*document, "u");
    Element& item = *ById(*document, "l3");
    Require(All(list, "div li:first-child") == "l1" && All(list, "ul") == "" && All(list, ":scope > .b") == "l4");
    Require(First(list, "li + li") == "l2" && First(list, "p") == "none" && First(list, "|*") == "none");
    Require(Matches(item, "div > ul > .a") == "yes" && Matches(item, "p") == "no" && Matches(item, ":scope") == "yes" && Matches(item, "p >") == "!");
    Require(Matches(item, "|*") == "no" && Matches(item, "*") == "yes");
    Require(Closest(item, "li") == "l3" && Closest(item, "div") == "r" && Closest(item, "p") == "none" && Closest(item, "!") == "!");
    Require(Closest(item, ":has(:scope)") == "none" && Closest(item, ":has(> .b)") == "u" && Closest(item, ":not(:scope)") == "u");
}

void TestStaticList() {
    const auto document = Load("<p id=a><p id=b>");
    const String text = StringOf("p");
    Element* first = ById(*document, "a");
    const std::uint32_t references = first->refCountAndParentBit;
    const auto result = _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(document.Get(), &text);
    Require(result.hasValue);
    StaticNodeList* list = result.value;
    const NodeListVtable& functions = *list->vtable;
    Require(list->refCount == 1 && !list->wrapper && list->nodes.size == 2 && first->refCountAndParentBit > references);
    Require(!functions.isLiveNodeList(list) && !functions.isChildNodeList(list) && !functions.isEmptyNodeList(list) && !functions.memoryCost(list));
    Dom::ParserRemoveChild(*first->parentNode, *first);
    Require(functions.length(list) == 2 && functions.item(list, 0) == first && IdOf(functions.item(list, 1)) == "b");
    Require(!functions.item(list, 2) && !functions.item(list, 0xffffffffu));
    RequireThrows<std::invalid_argument>([&] { functions.item(nullptr, 0); });

    int wrapper = 0;
    list->wrapper = &wrapper;
    RequireThrows<std::runtime_error>([&] { functions.destroyAndFree(list); });
    list->wrapper = nullptr;
    functions.destroy(list);
    Require(!list->nodes.size && !list->nodes.buffer);
    functions.destroyAndFree(list);
    Require(All(*document, "p") == "b");

    const auto nothing = _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(first = ById(*document, "b"), &text);
    Require(nothing.hasValue && !nothing.value->nodes.size && !functions.item(nothing.value, 0));
    const std::uint32_t before = first->refCountAndParentBit;
    functions.destroy(nothing.value);
    functions.destroyAndFree(nothing.value);
    Require(first->refCountAndParentBit == before);

    constexpr int Rounds = 1000;
    std::size_t bytes = 0;
    for (int round = 0; round <= Rounds; ++round) {
        const auto again = _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(document.Get(), &text);
        Require(again.hasValue && again.value->nodes.size == 1 && first->refCountAndParentBit > before);
        functions.destroyAndFree(again.value);
        Require(first->refCountAndParentBit == before);
        if (!round) bytes = LiveHeapBytes();
    }
    Require(LiveHeapBytes() < bytes + Rounds * sizeof(StaticNodeList) / 2);
}

void TestEmptyIds() {
    const auto document = Load(Pages[EmptyIds]);
    Element& body = *ById(*document, "body");
    Element& division = *const_cast<Element*>(Dom::FirstElementChild(body));
    Require(All(body, "[id='']") == "" && First(body, "[id='']") == "none" && All(division, "[id='']") == "");
    Require(Matches(division, "[id='']") == "yes" && Closest(*const_cast<Element*>(Dom::FirstElementChild(division)), "div[id='']") == "div");
    const auto separate = Create(*document, ElementName::HTML_p);
    Dom::ParserAppendChild(*separate, *CreateWith(*document, ElementName::HTML_p, NodeName::idAttr, StringOf("")));
    Require(All(*separate, "[id='']") == "p");
}

void TestThreads() {
    constexpr std::string_view selectors[] = {"*", "p", "[*|id]", "p > *", ":not(*)", "*|b", ".k", "[id='']"};
    constexpr std::string_view answers[] = {"html head body a b b", "a b", "a b", "b", "", "b", "a", ""};
    const auto ask = [&] {
        const auto document = Load("<!DOCTYPE html><p id=a class=k><b></b></p><p id=b></p>");
        bool isRight = true;
        for (std::size_t index = 0; index < std::size(selectors); ++index) isRight &= All(*document, selectors[index]) == answers[index];
        return isRight;
    };
    for (int round = 0; round < 2; ++round) {
        bool isRight = false;
        std::thread([&] { isRight = ask(); }).join();
        Require(isRight && ask());
    }
}

void TestCreatedNodes() {
    const auto document = Load("<p id=p></p><p id=q></p>");
    Element& paragraph = *ById(*document, "p");
    Dom::ParserAppendChild(paragraph, *Dom::CreateTextNode(*document, StringOf("")));
    Require(All(*document, "p:empty") == "p q");
    const auto element = Dom::CreateElement(*document, Markup::Name(String(), WtfAbi::AtomFrom("zz"), String()));
    Dom::ParserAppendChild(paragraph, *element);
    Require(All(*document, "p:empty") == "q" && All(*document, "|zz") == "zz" && All(*document, "|*, i") == "zz");
    Require(All(*document, "|*") == "" && Matches(*element, "|*") == "yes" && Matches(*element, ":scope") == "yes");
    const auto fields = Create(*document, ElementName::HTML_fieldset);
    Require(Matches(*fields, ":valid") == "stop" && Matches(*fields, "fieldset") == "yes");
    Require(All(*document, "body > :last-child") == "q" && All(*document, "body > :nth-last-child(2)") == "p");
    paragraph.parentNode->nodeFlags &= ~NodeFlagIsParsingChildrenFinished;
    Require(All(*document, "body > :last-child") == "" && All(*document, "body > :nth-last-child(2)") == "" && All(*document, "body > :first-child") == "p");
}

void TestClassWords() {
    for (const bool isQuirky : {false, true}) {
        const auto document = Load(std::string(isQuirky ? "" : "<!DOCTYPE html>") + "<p id=a class='Ab\tcd\nAB'><p id=b class=''><p id=c class=abc><p id=d class='x ab'><svg id=e class=ab></svg>");
        Require(All(*document, ".Ab") == (isQuirky ? "a d e" : "a") && All(*document, ".ab") == (isQuirky ? "a d e" : "d e") && All(*document, ".cd.AB") == "a");
        Require(All(*document, ".bc") == "" && All(*document, ".ab\\ ") == "" && All(*document, "p:not(.ab, .AB)") == "b c");
    }
}

void TestDocumentStates() {
    const auto document = Load("<p id=p lang=-en><svg id=s></svg><input id=i readonly>");
    Require(All(*document, "p:lang(en)") == "" && All(*document, "p:lang('-en')") == "stop");
    Require(All(*document, "body :read-write") == "" && All(*document, "body :read-only") == "p s i");
    document->designMode = DesignMode::On;
    Require(All(*document, "body :read-write") == "p" && All(*document, "body :read-only") == "s i");
}

void TestLinks() {
    const auto document = Load("<a id=a href=x></a><a id=b></a><area id=c href><link id=d href=x><svg><a id=e href=x /><a id=f xlink:href=x /><a id=g /></svg><math id=h href=x><mi id=i></mi></math>");
    for (const std::string_view selector : {":link", ":any-link", ":-webkit-any-link"}) Require(All(*document, selector) == "a c e f");
}

void TestControls() {
    const auto document = Load(
        "<form id=f><input id=e type=email value=x><input id=u type=url value=x><input id=n type=number value=x><input id=m type=number min=1><input id=p pattern=x value=y>"
        "<input id=r type=range step=2></form><select id=s required><option id=o selected></select><video id=v></video><input id=x type=radio form=f name=x checked>"
        "<input id=y type=radio name=y checked><input id=z type=radio name=y checked><input id=q type=file required><input id=k type=file>");
    for (const std::string_view id : {"e", "u", "n", "p", "r", "s", "f"}) Require(Matches(*ById(*document, id), ":valid") == "stop");
    Require(Matches(*ById(*document, "m"), ":in-range") == "stop" && Matches(*ById(*document, "m"), ":out-of-range") == "stop" && Matches(*ById(*document, "m"), ":valid") == "yes");
    Require(Matches(*ById(*document, "v"), ":paused") == "stop" && Matches(*ById(*document, "v"), ":hover") == "no" && Matches(*ById(*document, "s"), ":paused") == "no");
    for (const std::string_view id : {"o", "x", "y", "z"}) Require(Matches(*ById(*document, id), ":checked") == "stop");
    Require(Matches(*ById(*document, "q"), ":invalid") == "yes" && Matches(*ById(*document, "k"), ":valid") == "yes");
    Require(Matches(*ById(*document, "y"), ":default") == "yes" && Matches(*ById(*document, "y"), ":indeterminate") == "no");
}

void TestFormAttributes() {
    const auto document = Load("<table><form id=f><tr><td><input id=a type=submit form=f><button id=b></button><input id=c type=radio name=g checked><input id=d type=radio name=g form=x checked></table>");
    for (const std::string_view id : {"a", "b"}) Require(Matches(*ById(*document, id), ":default") == "stop");
    for (const std::string_view state : {":checked", ":indeterminate"}) Require(Matches(*ById(*document, "d"), state) == "stop");
    struct Case {
        std::string_view other;
        std::string_view checked;
        std::string_view valid;
    };
    constexpr Case cases[] = {{"form=h", "yes", "yes"}, {"form=h checked", "stop", "stop"}, {"form=f", "stop", "stop"}, {"form=none", "yes", "yes"}, {"form=none checked", "stop", "stop"}};
    for (const auto& [other, checked, valid] : cases) {
        for (const std::string_view place : {"in f", "in h"}) {
            const auto radio = "<input id=b type=radio name=g " + std::string(other) + ">";
            const auto page = Load("<form id=f><input id=a type=radio name=g checked>" + (place == "in f" ? radio : "") + "</form><form id=h>" + (place == "in h" ? radio : "") + "</form>");
            Require(Matches(*ById(*page, "a"), ":checked") == checked && Matches(*ById(*page, "a"), ":valid") == valid);
            Require(Matches(*ById(*page, "b"), ":indeterminate") == "stop");
        }
    }
}

void TestElementsWithoutTheirTree() {
    struct Case {
        std::string_view id;
        std::string_view state;
        std::string_view answer;
    };
    constexpr Case cases[] = {
        {"f", ":valid", "yes"}, {"f", ":invalid", "no"}, {"t", ":disabled", "yes"}, {"t", ":enabled", "no"}, {"t", ":read-write", "no"}, {"t", ":read-only", "yes"}, {"t", ":valid", "no"},
        {"o", ":disabled", "yes"}, {"o", ":checked", "stop"}, {"r", ":checked", "yes"}, {"r", ":indeterminate", "no"}, {"r", ":valid", "yes"}, {"g", ":in-range", "yes"}, {"a", ":default", "yes"}, {"a", ":enabled", "yes"}};
    constexpr Case always[] = {
        {"b", ":checked", "yes"}, {"b", ":default", "yes"}, {"r", ":default", "yes"}, {"d", ":disabled", "yes"}, {"d", ":default", "no"}, {"t", ":optional", "yes"}, {"t", ":placeholder-shown", "yes"}, {"p", "p.x", "yes"}};
    const auto document = Load("<div id=root><form id=f></form><fieldset disabled><input id=t placeholder=p></fieldset><select><optgroup disabled><option id=o></optgroup></select>"
        "<input id=r type=radio name=g checked><input id=g type=range><button id=a form=f></button><input id=b type=checkbox checked><button id=d form=f disabled></button><p id=p class=x></p><p id=k><input id=n></p></div>");
    const Dom::Ref<Element> parent(ById(*document, "k")), child(ById(*document, "n"));
    std::vector<Dom::Ref<Element>> elements, others;
    for (const Case& test : cases) elements.emplace_back(ById(*document, test.id));
    for (const Case& test : always) others.emplace_back(ById(*document, test.id));
    for (std::size_t index = 0; index < std::size(cases); ++index) Require(Matches(*elements[index], cases[index].state) == cases[index].answer);
    Element& root = *ById(*document, "root");
    Dom::ParserRemoveChild(*root.parentNode, root);
    for (std::size_t index = 0; index < std::size(cases); ++index) Require(!elements[index]->parentNode && Matches(*elements[index], cases[index].state) == "stop");
    for (std::size_t index = 0; index < std::size(always); ++index) Require(Matches(*others[index], always[index].state) == always[index].answer);
    Require(child->parentNode == &*parent && !parent->parentNode && Matches(*child, ":disabled") == "stop" && Matches(*child, "p > input") == "yes");
}

void TestFocusAndTarget() {
    constexpr std::string_view Text = "<input id=i><a id=t></a>";
    const auto page = PageWithEncoding(u"UTF-8");
    const auto document = Load(Text, page);
    Element& input = *ById(*document, "i");
    for (const std::string_view state : {":focus", ":focus-visible", ":focus-within", ":target", ":hover", ":active"}) Require(All(*document, state) == "");
    Require(Matches(input, ":window-inactive") == "stop" && Matches(input, "input") == "yes");
    document->focusedElement = &input;
    Require(Matches(input, ":focus") == "stop" && Matches(input, ":target") == "no");
    document->focusedElement = nullptr;
    document->cssTarget = &input;
    Require(All(*document, ":target") == "i");
    document->cssTarget = nullptr;

    const auto anchored = Load(Text, page, u"http://host/dir/page.html?a#t");
    Require(All(*anchored, ":target") == "stop" && All(*anchored, ":focus") == "stop" && All(*anchored, "a") == "t");
    const auto empty = Load(Text, page, u"http://host/dir/page.html#");
    Require(All(*empty, ":target") == "" && All(*empty, ":focus") == "");
    const auto focusing = Load("<p id=p><b id=b AutoFocus>", page);
    Require(All(*focusing, ":focus") == "stop" && All(*focusing, "b:focus-within") == "stop" && All(*focusing, "i:focus") == "" && All(*focusing, ":target") == "");
    Require(All(*Load("<template><input autofocus></template><p id=p>", page), ":focus") == "");
    Require(All(*Load("<input autofocus>"), ":focus") == "" && All(*Load(Text, {true, false}, u"http://host/#t"), ":target, :focus") == "");
}

void TestDepth() {
    std::string selector;
    std::string page;
    for (int level = 0; level < 1100; ++level) {
        selector += "* ~ ";
        page += "<i></i>";
    }
    Require(All(*Load(page), selector + "*") == "stop");
}

void TestRefusals() {
    const auto document = Load("<p id=p>");
    Element* element = ById(*document, "p");
    const String text = StringOf("p");
    const auto requireRefusal = [&](Element* self, const String* selector) {
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore13ContainerNode13querySelectorERKN3WTF6StringE(self, selector); });
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(self, selector); });
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element7matchesERKN3WTF6StringE(self, selector); });
        RequireThrows<std::invalid_argument>([&] { _ZN7WebCore7Element7closestERKN3WTF6StringE(self, selector); });
    };
    requireRefusal(nullptr, &text);
    requireRefusal(element, nullptr);
    const String none;
    Require(!_ZN7WebCore7Element7matchesERKN3WTF6StringE(element, &none).hasValue);
    for (const std::uint32_t version : {0x05500000u, 0x09000000u}) {
        ProgramSdkVersion::Set(version);
        Require(Matches(*element, "p") == "stop" && Closest(*element, "p") == "stop" && All(*document, "p") == "stop" && First(*document, "p") == "stop");
    }
    ProgramSdkVersion::Set(0x08600000u);
    Require(All(*document, "p") == "p");
    ProgramSdkVersion::Set(0x06000000u);
}

void TestSwitchedOffSelectors() {
    const auto document = Load("<p id=p><b id=b>");
    const auto set = [](std::u16string_view key, bool value) { Preferences().SetExperimentalFeature(key, value); };
    set(u"HasPseudoClassEnabled", true);
    set(u"FocusVisibleEnabled", true);
    Require(All(*document, ":has(b)") == "html body p");
    set(u"FocusVisibleEnabled", false);
    Require(All(*document, ":focus-visible") == "stop" && All(*document, ":has(b)") == "html body p");
    set(u"HasPseudoClassEnabled", false);
    Require(All(*document, ":has(b)") == "stop" && All(*document, ":not(i, :has(b))") == "stop");
    Require(All(*document, "p, :focus") == "p");
}

void TestQueries() {
    TestThreads();
    TestRows();
    TestScope();
    TestStaticList();
    TestEmptyIds();
    TestCreatedNodes();
    TestClassWords();
    TestDocumentStates();
    TestLinks();
    TestControls();
    TestFormAttributes();
    TestElementsWithoutTheirTree();
    TestFocusAndTarget();
    TestDepth();
    TestRefusals();
    TestSwitchedOffSelectors();
}

}

int main() {
    return RunTests(TestQueries);
}
