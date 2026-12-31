#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;

enum Answer : unsigned { Text = 1, TextField = 2, Email = 4, File = 8, Number = 16, Password = 32, Search = 64, Telephone = 128, Url = 256, DateOrTime = 512 };

unsigned AnswersFor(const Element* input) {
    unsigned answers = 0;
    if (_ZNK7WebCore16HTMLInputElement6isTextEv(input)) answers |= Text;
    if (_ZNK7WebCore16HTMLInputElement11isTextFieldEv(input)) answers |= TextField;
    if (_ZNK7WebCore16HTMLInputElement12isEmailFieldEv(input)) answers |= Email;
    if (_ZNK7WebCore16HTMLInputElement12isFileUploadEv(input)) answers |= File;
    if (_ZNK7WebCore16HTMLInputElement13isNumberFieldEv(input)) answers |= Number;
    if (_ZNK7WebCore16HTMLInputElement15isPasswordFieldEv(input)) answers |= Password;
    if (_ZNK7WebCore16HTMLInputElement13isSearchFieldEv(input)) answers |= Search;
    if (_ZNK7WebCore16HTMLInputElement16isTelephoneFieldEv(input)) answers |= Telephone;
    if (_ZNK7WebCore16HTMLInputElement10isURLFieldEv(input)) answers |= Url;
    if (_ZNK7WebCore16HTMLInputElement11isDateFieldEv(input)) answers |= DateOrTime;
    if (_ZNK7WebCore16HTMLInputElement20isDateTimeLocalFieldEv(input)) answers |= DateOrTime;
    if (_ZNK7WebCore16HTMLInputElement12isMonthFieldEv(input)) answers |= DateOrTime;
    if (_ZNK7WebCore16HTMLInputElement11isTimeFieldEv(input)) answers |= DateOrTime;
    if (_ZNK7WebCore16HTMLInputElement11isWeekFieldEv(input)) answers |= DateOrTime;
    return answers;
}

void TestTypes() {
    struct Case {
        std::u16string_view attribute;
        unsigned answers;
    };
    constexpr unsigned Default = Text | TextField;
    constexpr Case cases[] = {
        {u"", Default},
        {u"type", Default},
        {u"type=text", Default},
        {u"type=EMail", Default | Email},
        {u"type=emai", Default},
        {u"type=' email'", Default},
        {u"type='email '", Default},
        {u"type='file&#10;'", Default},
        {u"type=password", Default | Password},
        {u"type=passwords", Default},
        {u"type=search", Default | Search},
        {u"type=\u017fearch", Default},
        {u"type=tel", Default | Telephone},
        {u"type=telephone", Default},
        {u"type=url", Default | Url},
        {u"type=number", TextField | Number},
        {u"type=file", File},
        {u"type=button", 0},
        {u"type=checkbox", 0},
        {u"type=hidden", 0},
        {u"type=image", 0},
        {u"type=radio", 0},
        {u"type=range", 0},
        {u"type=reset", 0},
        {u"type=submit", 0},
        {u"type=color", Default},
        {u"type=date", Default},
        {u"type=datetime-local", Default},
        {u"type=month", Default},
        {u"type=time", Default},
        {u"type=week", Default},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<input id=input ").append(test.attribute).append(u">"));
        Require(AnswersFor(ById(*document, "input")) == test.answers);
    }
    const auto document = Parse(u"");
    Require(AnswersFor(CreateWith(*document, ElementName::HTML_input, NodeName::typeAttr, String()).Get()) == Default);
    Require(AnswersFor(CreateWith(*document, ElementName::HTML_input, NodeName::typeAttr, WtfAbi::MakeString(u"number")).Get()) == (TextField | Number));
}

void TestAttributes() {
    const auto document = Parse(u"<input id=none><input id=empty type=image alt value multiple><input id=set type=file alt=' \u4e2d ' value='a\nb' multiple=false>");
    const Element* none = ById(*document, "none");
    Require(!_ZNK7WebCore16HTMLInputElement3altEv(none).impl && !_ZNK7WebCore16HTMLInputElement12defaultValueEv(none).impl && !_ZNK7WebCore16HTMLInputElement8multipleEv(none));
    const Element* empty = ById(*document, "empty");
    Require(Is(_ZNK7WebCore16HTMLInputElement3altEv(empty), "") && Is(_ZNK7WebCore16HTMLInputElement12defaultValueEv(empty), "") && _ZNK7WebCore16HTMLInputElement8multipleEv(empty));
    const Element* set = ById(*document, "set");
    Require(_ZNK7WebCore16HTMLInputElement3altEv(set).impl == Dom::AttributeValue(*set, NodeName::altAttr) && Dom::UnitsOf(_ZNK7WebCore16HTMLInputElement3altEv(set).impl) == u" \u4e2d ");
    Require(_ZNK7WebCore16HTMLInputElement12defaultValueEv(set).impl == Dom::AttributeValue(*set, NodeName::valueAttr) && Is(_ZNK7WebCore16HTMLInputElement12defaultValueEv(set), "a\nb"));
    Require(_ZNK7WebCore16HTMLInputElement8multipleEv(set));

    const auto loose = Create(*document, ElementName::HTML_input);
    for (const NodeName attribute : {NodeName::altAttr, NodeName::valueAttr, NodeName::multipleAttr, NodeName::sizeAttr}) {
        const auto withoutValue = CreateWith(*document, ElementName::HTML_input, attribute, String());
        Require(!_ZNK7WebCore16HTMLInputElement3altEv(withoutValue.Get()).impl && !_ZNK7WebCore16HTMLInputElement12defaultValueEv(withoutValue.Get()).impl);
        Require(_ZNK7WebCore16HTMLInputElement8multipleEv(withoutValue.Get()) == (attribute == NodeName::multipleAttr) && _ZNK7WebCore16HTMLInputElement4sizeEv(withoutValue.Get()) == 20);
    }
    SetFirstAttribute(*loose, NodeName::altAttr, WtfAbi::MakeString(u"text"));
    Require(Is(_ZNK7WebCore16HTMLInputElement3altEv(loose.Get()), "text") && !_ZNK7WebCore16HTMLInputElement8multipleEv(loose.Get()));
}

void TestSize() {
    struct Case {
        std::u16string_view attribute;
        unsigned size;
    };
    constexpr Case cases[] = {
        {u"", 20},
        {u"size", 20},
        {u"size=0", 20},
        {u"size=1", 1},
        {u"size=' +7px'", 7},
        {u"size=-1", 20},
        {u"size=x5", 20},
        {u"size=2147483647", 2147483647},
        {u"size=2147483648", 20},
        {u"size=4294967297", 20},
        {u"type=file size=3", 3},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<input id=input ").append(test.attribute).append(u">"));
        Require(_ZNK7WebCore16HTMLInputElement4sizeEv(ById(*document, "input")) == test.size);
    }
}

void TestColors() {
    const auto document = Parse(u"<input id=input type=color list=list value=#112233><datalist id=list><option value=#445566></datalist>");
    const auto colors = _ZNK7WebCore16HTMLInputElement15suggestedColorsEv(ById(*document, "input"));
    Require(!colors.buffer && !colors.capacity && !colors.size);
}

void TestStops() {
    const auto document = Parse(u"<input id=input>");
    RequireStops(ById(*document, "input"),
        _ZNK7WebCore16HTMLInputElement3altEv, _ZNK7WebCore16HTMLInputElement12defaultValueEv, _ZNK7WebCore16HTMLInputElement8multipleEv, _ZNK7WebCore16HTMLInputElement4sizeEv, _ZNK7WebCore16HTMLInputElement15suggestedColorsEv,
        _ZNK7WebCore16HTMLInputElement6isTextEv, _ZNK7WebCore16HTMLInputElement11isTextFieldEv, _ZNK7WebCore16HTMLInputElement12isEmailFieldEv,
        _ZNK7WebCore16HTMLInputElement12isFileUploadEv, _ZNK7WebCore16HTMLInputElement13isNumberFieldEv, _ZNK7WebCore16HTMLInputElement15isPasswordFieldEv,
        _ZNK7WebCore16HTMLInputElement13isSearchFieldEv, _ZNK7WebCore16HTMLInputElement16isTelephoneFieldEv, _ZNK7WebCore16HTMLInputElement10isURLFieldEv,
        _ZNK7WebCore16HTMLInputElement11isDateFieldEv, _ZNK7WebCore16HTMLInputElement20isDateTimeLocalFieldEv, _ZNK7WebCore16HTMLInputElement12isMonthFieldEv,
        _ZNK7WebCore16HTMLInputElement11isTimeFieldEv, _ZNK7WebCore16HTMLInputElement11isWeekFieldEv);
}

}

int main() {
    return RunTests([] {
        TestTypes();
        TestAttributes();
        TestSize();
        TestColors();
        TestStops();
    });
}
