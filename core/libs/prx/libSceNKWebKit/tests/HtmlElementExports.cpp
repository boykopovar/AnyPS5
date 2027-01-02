#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include <iterator>
#include <thread>

namespace {

using namespace NKWebKit::ElementTests;
using namespace NKWebKit;

std::u16string DivisionWith(std::u16string_view attributes) {
    return std::u16string(u"<div id=x ").append(attributes).append(u">");
}

void TestTitleAndDirection() {
    const auto document = Parse(u"<div id=a title='A b' dir=RTL></div><div id=b title='' dir=''></div><div id=c></div><div id=d dir=ltr></div><div id=e dir=Auto></div><div id=f dir=' ltr'></div><div id=g dir=rt></div>");
    Require(Is(_ZNK7WebCore11HTMLElement5titleEv(ById(*document, "a")), "A b"));
    const String empty = _ZNK7WebCore11HTMLElement5titleEv(ById(*document, "b"));
    Require(empty.impl && !empty.impl->length);
    Require(!_ZNK7WebCore11HTMLElement5titleEv(ById(*document, "c")).impl);
    const auto direction = [&](std::string_view id) { return _ZNK7WebCore11HTMLElement3dirEv(ById(*document, id)); };
    Require(Is(direction("a")->string, "rtl") && Is(direction("d")->string, "ltr") && Is(direction("e")->string, "auto"));
    Require(direction("a")->string.impl == WtfAbi::AtomFrom("rtl").impl && direction("a") == direction("a"));
    for (const std::string_view id : {"b", "c", "f", "g"}) Require(!direction(id)->string.impl);
    Require(!_ZNK7WebCore11HTMLElement3dirEv(CreateWith(*document, ElementName::HTML_div, NodeName::dirAttr, WtfAbi::MakeString(u"\u017ftr")).Get())->string.impl);
    Require(!_ZNK7WebCore11HTMLElement3dirEv(CreateWith(*document, ElementName::HTML_div, NodeName::dirAttr, WtfAbi::MakeString(u"\u0012tl")).Get())->string.impl);
}

void TestDirectionOfWideAtoms() {
    std::thread([] {
        const auto wideAtom = [](std::u16string_view text) { return WtfAbi::AtomFrom(_ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()))); };
        const String leftToRight = wideAtom(u"ltr"), rightToLeft = wideAtom(u"rtl"), automatic = wideAtom(u"auto");
        for (const String* const atom : {&leftToRight, &rightToLeft, &automatic}) Require(!WtfAbi::ViewOf(atom->impl).is8Bit);
        const auto document = Parse(u"<div id=a dir=LTR></div><div id=b dir=rtl></div><div id=c dir=auto></div><div id=d dir=x></div>");
        const auto direction = [&](std::string_view id) { return _ZNK7WebCore11HTMLElement3dirEv(ById(*document, id))->string.impl; };
        Require(direction("a") == leftToRight.impl && direction("b") == rightToLeft.impl && direction("c") == automatic.impl && !direction("d"));
        Require(_ZNK7WebCore8Document3dirEv(Parse(u"<html dir=RTL>").Get())->string.impl == rightToLeft.impl);
    }).join();
}

void TestInheritedStates() {
    struct Case {
        std::u16string_view attributes;
        bool translate;
        bool spellcheck;
    };
    constexpr Case cases[] = {
        {u"", true, true},
        {u"translate=no spellcheck=false", false, false},
        {u"translate=NO spellcheck=FALSE", false, false},
        {u"translate='' spellcheck=''", true, true},
        {u"translate=Yes spellcheck=True", true, true},
        {u"translate=false spellcheck=no", true, true},
        {u"translate='no ' spellcheck='false '", true, true},
        {u"translate spellcheck", true, true},
    };
    for (const Case& test : cases) {
        const auto document = Parse(DivisionWith(test.attributes));
        Require(_ZNK7WebCore11HTMLElement9translateEv(ById(*document, "x")) == test.translate);
        Require(_ZNK7WebCore11HTMLElement10spellcheckEv(ById(*document, "x")) == test.spellcheck);
    }

    const auto document = Parse(
        u"<div translate=no spellcheck=false><p id=a>1</p><p id=b translate=yes spellcheck=true><b id=c>2</b></p><p translate='' spellcheck=''><i id=d>3</i></p>"
        u"<p translate=maybe spellcheck=maybe><u id=e>4</u></p><p id=f translate=bad spellcheck=bad>5</p></div>"
        u"<svg translate=no spellcheck=false><foreignObject><q id=g>6</q></foreignObject></svg>");
    struct Place {
        std::string_view id;
        bool translate;
        bool spellcheck;
    };
    constexpr Place places[] = {{"a", false, false}, {"b", true, true}, {"c", true, true}, {"d", true, true}, {"e", false, false}, {"f", false, false}, {"g", true, false}};
    for (const Place& place : places) {
        Require(_ZNK7WebCore11HTMLElement9translateEv(ById(*document, place.id)) == place.translate);
        Require(_ZNK7WebCore11HTMLElement10spellcheckEv(ById(*document, place.id)) == place.spellcheck);
    }
}

void TestContentEditable() {
    struct Case {
        std::u16string_view attributes;
        std::string_view value;
    };
    constexpr Case cases[] = {
        {u"", "inherit"}, {u"contenteditable", "true"}, {u"contenteditable=''", "true"}, {u"contenteditable=TRUE", "true"}, {u"contenteditable=False", "false"},
        {u"contenteditable=PlainText-Only", "plaintext-only"}, {u"contenteditable=plaintext", "inherit"}, {u"contenteditable=inherit", "inherit"}, {u"contenteditable=' true'", "inherit"}, {u"contenteditable=\"plaintext\r\nonly\"", "inherit"},
    };
    for (const Case& test : cases) Require(Is(_ZNK7WebCore11HTMLElement15contentEditableEv(ById(*Parse(DivisionWith(test.attributes)), "x")), test.value));
    const auto inherited = Parse(u"<div contenteditable=true><p id=x></p></div>");
    Require(Is(_ZNK7WebCore11HTMLElement15contentEditableEv(ById(*inherited, "x")), "inherit"));
    const auto carriageReturn = CreateWith(*inherited, ElementName::HTML_div, NodeName::contenteditableAttr, WtfAbi::MakeString(u"plaintext\ronly"));
    Require(Is(_ZNK7WebCore11HTMLElement15contentEditableEv(carriageReturn.Get()), "plaintext-only"));
}

void TestKeyboardHints() {
    constexpr std::string_view modes[] = {"none", "text", "tel", "url", "email", "numeric", "decimal", "search"};
    constexpr std::string_view hints[] = {"enter", "done", "go", "next", "previous", "search", "send"};
    const auto document = Parse(u"<div id=none></div><div inputmode=numeric enterkeyhint=go><p id=child></p></div>");
    const auto mode = [&](std::u16string_view value) { return static_cast<int>(_ZNK7WebCore11HTMLElement18canonicalInputModeEv(CreateWith(*document, ElementName::HTML_input, NodeName::inputmodeAttr, WtfAbi::MakeString(value)).Get())); };
    const auto hint = [&](std::u16string_view value) { return static_cast<int>(_ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv(CreateWith(*document, ElementName::HTML_input, NodeName::enterkeyhintAttr, WtfAbi::MakeString(value)).Get())); };
    for (std::size_t index = 0; index < std::size(modes); ++index) {
        std::u16string name(modes[index].begin(), modes[index].end());
        Require(mode(name) == static_cast<int>(index) + 1);
        name.back() -= 'a' - 'A';
        Require(mode(name) == static_cast<int>(index) + 1);
        name.back() -= 'A' - '\1';
        Require(mode(name) == 0);
    }
    for (std::size_t index = 0; index < std::size(hints); ++index) {
        std::u16string name(hints[index].begin(), hints[index].end());
        Require(hint(name) == static_cast<int>(index) + 1);
        name.front() -= 'a' - 'A';
        Require(hint(name) == static_cast<int>(index) + 1);
        name.push_back(u' ');
        Require(hint(name) == 0);
    }
    for (const std::u16string_view value : {u"", u"telephone", u"unspecified", u"ur", u" url", u"\u017fearch"}) Require(mode(value) == 0 && hint(value) == 0);
    for (const std::string_view id : {"none", "child"}) {
        Require(_ZNK7WebCore11HTMLElement18canonicalInputModeEv(ById(*document, id)) == InputMode::Unspecified);
        Require(_ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv(ById(*document, id)) == EnterKeyHint::Unspecified);
    }
}

void TestForm() {
    const auto document = Parse(u"<form id=outer><div id=a><b id=b></b></div></form><p id=c></p>");
    Element* outer = ById(*document, "outer");
    Require(_ZNK7WebCore11HTMLElement4formEv(ById(*document, "a")) == outer && _ZNK7WebCore11HTMLElement4formEv(ById(*document, "b")) == outer);
    Require(!_ZNK7WebCore11HTMLElement4formEv(outer) && !_ZNK7WebCore11HTMLElement4formEv(ById(*document, "c")));
    const auto inner = Create(*document, ElementName::HTML_form);
    const auto division = Create(*document, ElementName::HTML_div);
    const auto svgForm = CreateSvg(*document, "form");
    const auto text = Create(*document, ElementName::HTML_b);
    Dom::ParserAppendChild(*outer, *inner);
    Dom::ParserAppendChild(*inner, *svgForm);
    Dom::ParserAppendChild(*svgForm, *division);
    Require(_ZNK7WebCore11HTMLElement4formEv(division.Get()) == inner.Get() && _ZNK7WebCore11HTMLElement4formEv(inner.Get()) == outer);
    Require(!_ZNK7WebCore11HTMLElement4formEv(text.Get()));
}

void TestStops() {
    const auto document = Parse(u"<div id=x title=t dir=ltr>");
    RequireStops(ById(*document, "x"), _ZNK7WebCore11HTMLElement5titleEv, _ZNK7WebCore11HTMLElement3dirEv, _ZNK7WebCore11HTMLElement9translateEv, _ZNK7WebCore11HTMLElement10spellcheckEv, _ZNK7WebCore11HTMLElement15contentEditableEv,
        _ZNK7WebCore11HTMLElement18canonicalInputModeEv, _ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv, _ZNK7WebCore11HTMLElement4formEv);
}

void Tests() {
    TestTitleAndDirection();
    TestDirectionOfWideAtoms();
    TestInheritedStates();
    TestContentEditable();
    TestKeyboardHints();
    TestForm();
    TestStops();
}

}

int main() {
    return RunTests(Tests);
}
