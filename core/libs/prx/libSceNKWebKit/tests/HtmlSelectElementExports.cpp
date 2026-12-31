#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;

void AppendText(Document& document, Element& parent, std::u16string_view text) {
    Dom::ParserAppendChild(parent, *Dom::CreateTextNode(document, WtfAbi::MakeString(text)));
}

bool Holds(const String& string, std::u16string_view text) {
    return string.impl && Dom::UnitsOf(string.impl) == text;
}

void TestOptionTexts() {
    struct Case {
        std::u16string_view option;
        std::u16string_view text;
        std::u16string_view value;
        std::u16string_view label;
    };
    constexpr Case cases[] = {
        {u">", u"", u"", u""},
        {u"> a \n\t b&#12;&#13;c ", u"a b c", u"a b c", u"a b c"},
        {u">a\u00a0 \u2003b&#11;", u"a\u00a0 \u2003b\v", u"a\u00a0 \u2003b\v", u"a\u00a0 \u2003b\v"},
        {u"value>x", u"x", u"", u"x"},
        {u"value=' v  w '>x", u"x", u" v  w ", u"x"},
        {u"label>x", u"x", u"x", u""},
        {u"label=' \nl  m\u00a0 '>x", u"x", u"x", u"l  m\u00a0"},
        {u">a<!--c--><script>no</script>b", u"ab", u"ab", u"ab"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<select><option id=option ").append(test.option).append(u"</option></select>"));
        const Element* option = ById(*document, "option");
        Require(Holds(_ZNK7WebCore17HTMLOptionElement4textEv(option), test.text));
        Require(Holds(_ZNK7WebCore17HTMLOptionElement5valueEv(option), test.value));
        Require(Holds(_ZNK7WebCore17HTMLOptionElement5labelEv(option), test.label));
    }

    const auto document = Parse(u"");
    const auto option = Create(*document, ElementName::HTML_option);
    const auto bold = Create(*document, ElementName::HTML_b);
    const auto script = CreateSvg(*document, "script");
    const auto shape = CreateSvg(*document, "g");
    const auto style = Create(*document, ElementName::HTML_style);
    AppendText(*document, *option, u" one");
    AppendText(*document, *script, u"no");
    Dom::ParserAppendChild(*shape, *script);
    AppendText(*document, *shape, u" two");
    Dom::ParserAppendChild(*bold, *shape);
    Dom::ParserAppendChild(*option, *bold);
    AppendText(*document, *style, u" and");
    Dom::ParserAppendChild(*option, *style);
    AppendText(*document, *option, u" three");
    const Dom::NewAttribute attributes[] = {
        {Markup::NameForNode(NodeName::nameAttr), String()},
        {Markup::NameForNode(NodeName::valueAttr), String()},
        {Markup::NameForNode(NodeName::labelAttr), String()},
    };
    Dom::ParserSetAttributes(*option, attributes);
    Require(Holds(_ZNK7WebCore17HTMLOptionElement4textEv(option.Get()), u"one two and three"));
    Require(Holds(_ZNK7WebCore17HTMLOptionElement5valueEv(option.Get()), u"one two and three"));
    Require(Holds(_ZNK7WebCore17HTMLOptionElement5labelEv(option.Get()), u"one two and three"));
}

void TestGroupLabels() {
    struct Case {
        std::u16string_view attribute;
        std::u16string_view label;
    };
    constexpr Case cases[] = {
        {u"label", u""},
        {u"label='  a \n b '", u"a b"},
        {u"label='a&#11;b\u00a0c'", u"a b\u00a0c"},
        {u"label='a\u2003\u2029b\u3000'", u"a \u2029b"},
        {u"label='\u200b\u4e2d'", u"\u200b\u4e2d"},
        {u"label='\u0085a\u0085b'", u"\u0085a\u0085b"},
        {u"label='&#28;a&#29;b&#30;c&#31;'", u"\u001ca\u001db\u001ec\u001f"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<select><optgroup id=group ").append(test.attribute).append(u"></select>"));
        Require(Holds(_ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv(ById(*document, "group")), test.label));
    }
    const auto document = Parse(u"<select><optgroup id=group></select>");
    Require(!_ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv(ById(*document, "group")).impl);
    Require(!_ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv(CreateWith(*document, ElementName::HTML_optgroup, NodeName::labelAttr, String()).Get()).impl);
}

void TestOptionsOfASelect() {
    const auto document = Parse(u"<select id=select>text<option id=first>1<hr><optgroup id=group><option id=second>2<option id=third>3</optgroup>"
                                u"<option id=fourth>4</select><select id=empty></select><datalist><option id=loose></datalist>");
    const Element* select = ById(*document, "select");
    const Element* empty = ById(*document, "empty");
    Require(_ZNK7WebCore17HTMLSelectElement6lengthEv(select) == 4 && _ZNK7WebCore17HTMLSelectElement6lengthEv(empty) == 0 && !_ZN7WebCore17HTMLSelectElement4itemEj(empty, 0));
    int index = 0;
    for (const char* id : {"first", "second", "third", "fourth"}) {
        const Element* option = ById(*document, id);
        Require(_ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(option) == select && _ZNK7WebCore17HTMLOptionElement5indexEv(option) == index);
        Require(_ZN7WebCore17HTMLSelectElement4itemEj(select, static_cast<unsigned>(index)) == option);
        ++index;
    }
    Require(!_ZN7WebCore17HTMLSelectElement4itemEj(select, 4) && !_ZN7WebCore17HTMLSelectElement4itemEj(select, 0xffffffffu));
    Require(_ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv(ById(*document, "group")) == select);
    const Element* loose = ById(*document, "loose");
    Require(!_ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(loose) && _ZNK7WebCore17HTMLOptionElement5indexEv(loose) == 0);
}

void TestOptionsInOtherPlaces() {
    const auto document = Parse(u"");
    const auto select = Create(*document, ElementName::HTML_select);
    const auto group = Create(*document, ElementName::HTML_optgroup);
    const auto nested = Create(*document, ElementName::HTML_optgroup);
    const auto box = Create(*document, ElementName::HTML_div);
    const auto option = Create(*document, ElementName::HTML_option);
    const auto inGroup = Create(*document, ElementName::HTML_option);
    const auto inNested = Create(*document, ElementName::HTML_option);
    const auto inBox = Create(*document, ElementName::HTML_option);
    Dom::ParserAppendChild(*select, *CreateSvg(*document, "option"));
    Dom::ParserAppendChild(*select, *option);
    Dom::ParserAppendChild(*nested, *inNested);
    Dom::ParserAppendChild(*group, *nested);
    Dom::ParserAppendChild(*group, *inGroup);
    Dom::ParserAppendChild(*select, *group);
    Dom::ParserAppendChild(*box, *inBox);
    Dom::ParserAppendChild(*select, *box);
    Require(_ZNK7WebCore17HTMLSelectElement6lengthEv(select.Get()) == 2 && !_ZN7WebCore17HTMLSelectElement4itemEj(select.Get(), 2));
    Require(_ZN7WebCore17HTMLSelectElement4itemEj(select.Get(), 0) == option.Get() && _ZN7WebCore17HTMLSelectElement4itemEj(select.Get(), 1) == inGroup.Get());
    Require(_ZNK7WebCore17HTMLOptionElement5indexEv(inGroup.Get()) == 1);
    for (const Element* outside : {inNested.Get(), inBox.Get()}) {
        Require(_ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(outside) == select.Get() && _ZNK7WebCore17HTMLOptionElement5indexEv(outside) == 0);
    }
    Require(_ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv(nested.Get()) == select.Get());
    Require(!_ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv(Create(*document, ElementName::HTML_optgroup).Get()));

    const auto foreign = CreateSvg(*document, "select");
    const auto lost = Create(*document, ElementName::HTML_option);
    Dom::ParserAppendChild(*foreign, *lost);
    Require(!_ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv(lost.Get()));
}

void TestNamedItems() {
    const auto document = Parse(u"<select id=select><option id=a name=b><optgroup id=c><option name=c><option id=b></optgroup>"
                                u"<option id=A name=a><option id name=d><option name></select><p id=d></p>");
    const Element* select = ById(*document, "select");
    const auto named = [&](std::string_view name) {
        const AtomString atom{WtfAbi::AtomFrom(name)};
        return _ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(select, &atom);
    };
    Require(named("a") == _ZN7WebCore17HTMLSelectElement4itemEj(select, 0) && named("b") == _ZN7WebCore17HTMLSelectElement4itemEj(select, 2));
    Require(named("c") == _ZN7WebCore17HTMLSelectElement4itemEj(select, 1) && named("A") == _ZN7WebCore17HTMLSelectElement4itemEj(select, 3));
    Require(named("d") == _ZN7WebCore17HTMLSelectElement4itemEj(select, 4) && !named("D") && !named("e") && !named("a "));
    const AtomString none;
    Require(!named("") && !_ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(select, &none));
    RequireThrows<std::invalid_argument>([&] { _ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(select, nullptr); });

    const auto loose = Create(*document, ElementName::HTML_select);
    const auto option = CreateWith(*document, ElementName::HTML_option, NodeName::nameAttr, WtfAbi::MakeString(u"x"));
    Dom::ParserAppendChild(*loose, *CreateWith(*document, ElementName::HTML_option, NodeName::nameAttr, String()));
    Dom::ParserAppendChild(*loose, *option);
    const AtomString name{WtfAbi::AtomFrom("x")};
    Require(_ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(loose.Get(), &name) == option.Get());
}

void TestDisabledOptions() {
    const auto document = Parse(u"<select disabled><option id=enabled><option id=disabled disabled><optgroup disabled><option id=grouped></optgroup>"
                                u"<optgroup><option id=free></optgroup></select>");
    for (const char* id : {"enabled", "free"}) Require(!_ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(ById(*document, id)));
    for (const char* id : {"disabled", "grouped"}) Require(_ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(ById(*document, id)));
    const auto isDisabledIn = [&](const Ref<Element>& parent) {
        const auto option = Create(*document, ElementName::HTML_option);
        Dom::ParserAppendChild(*parent, *option);
        return _ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(option.Get());
    };
    const String empty = WtfAbi::MakeString(u"");
    const auto group = CreateWith(*document, ElementName::HTML_optgroup, NodeName::disabledAttr, empty);
    const auto box = Create(*document, ElementName::HTML_b);
    const auto nested = Create(*document, ElementName::HTML_optgroup);
    Dom::ParserAppendChild(*group, *box);
    Dom::ParserAppendChild(*group, *nested);
    Require(isDisabledIn(group));
    Require(!isDisabledIn(CreateWith(*document, ElementName::HTML_optgroup, NodeName::disabledAttr, String())));
    Require(!isDisabledIn(box) && !isDisabledIn(nested));
    Require(!_ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv(CreateWith(*document, ElementName::HTML_option, NodeName::disabledAttr, String()).Get()));
}

void TestStops() {
    const auto document = Parse(u"<select><option id=option></select>");
    const AtomString name{WtfAbi::AtomFrom("option")};
    RequireStops(ById(*document, "option"),
        _ZNK7WebCore17HTMLOptionElement4textEv, _ZNK7WebCore17HTMLOptionElement5valueEv, _ZNK7WebCore17HTMLOptionElement5labelEv,
        _ZNK7WebCore17HTMLOptionElement5indexEv, _ZNK7WebCore17HTMLOptionElement18ownerSelectElementEv, _ZNK7WebCore17HTMLOptionElement21isDisabledFormControlEv,
        _ZNK7WebCore19HTMLOptGroupElement14groupLabelTextEv, _ZNK7WebCore19HTMLOptGroupElement18ownerSelectElementEv,
        _ZNK7WebCore17HTMLSelectElement6lengthEv,
        [](const Element* select) { return _ZN7WebCore17HTMLSelectElement4itemEj(select, 0); },
        [&](const Element* select) { return _ZN7WebCore17HTMLSelectElement9namedItemERKN3WTF10AtomStringE(select, &name); });
}

}

int main() {
    return RunTests([] {
        TestOptionTexts();
        TestGroupLabels();
        TestOptionsOfASelect();
        TestOptionsInOtherPlaces();
        TestNamedItems();
        TestDisabledOptions();
        TestStops();
    });
}
