#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

#include <thread>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::ElementTests;

std::u16string FormWith(std::u16string_view attribute, std::u16string_view value) {
    std::u16string text = u"<form id=form ";
    text.append(attribute).append(value).append(u"></form><button id=button form").append(attribute).append(value).append(u"></button>");
    return text;
}

void TestActions() {
    struct Case {
        std::u16string_view value;
        std::string_view address;
    };
    constexpr Case cases[] = {
        {u"=' x?q '", "http://host/base/x?q"},
        {u"", "http://host/dir/page.html"},
        {u"=''", "http://host/dir/page.html"},
        {u"='  '", "http://host/base/"},
        {u"=https://Other:443/a", "https://other/a"},
        {u"=' http://[x '", "http://[x"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<base href=/base/>") + FormWith(u"action", test.value));
        Require(Is(_ZNK7WebCore15HTMLFormElement6actionEv(ById(*document, "form")), test.address));
        Require(Is(_ZNK7WebCore22HTMLFormControlElement10formActionEv(ById(*document, "button")), test.address));
    }
    const auto document = Parse(u"<form id=form></form><input id=input>");
    Require(_ZNK7WebCore15HTMLFormElement6actionEv(ById(*document, "form")).impl == document->url.impl && _ZNK7WebCore22HTMLFormControlElement10formActionEv(ById(*document, "input")).impl == document->url.impl);
    Require(Is(_ZNK7WebCore15HTMLFormElement6actionEv(CreateWith(*document, ElementName::HTML_form, NodeName::actionAttr, String()).Get()), "http://host/dir/page.html"));

    const auto latin1 = Parse(u"<form id=form action='?\u00e4'></form>", PageWithEncoding(u"windows-1252"));
    Require(Is(_ZNK7WebCore15HTMLFormElement6actionEv(ById(*latin1, "form")), "http://host/dir/page.html?%E4"));
}

void TestMethods() {
    struct Case {
        std::u16string_view value;
        std::string_view method;
    };
    constexpr Case cases[] = {{u"", "get"}, {u"=GET", "get"}, {u"=PoSt", "post"}, {u"=' post'", "get"}, {u"=pos", "get"}, {u"=posts", "get"}, {u"=dialogs", "get"}, {u"=dialo", "get"}};
    for (const Case& test : cases) {
        const auto document = Parse(FormWith(u"method", test.value));
        Require(Is(_ZNK7WebCore15HTMLFormElement6methodEv(ById(*document, "form")), test.method) && Is(_ZNK7WebCore22HTMLFormControlElement10formMethodEv(ById(*document, "button")), test.method));
    }
    const auto document = Parse(FormWith(u"method", u"=Dialog"));
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore15HTMLFormElement6methodEv(ById(*document, "form")); });
    RequireThrows<std::runtime_error>([&] { _ZNK7WebCore22HTMLFormControlElement10formMethodEv(ById(*document, "button")); });
    Require(Is(_ZNK7WebCore15HTMLFormElement6methodEv(Create(*document, ElementName::HTML_form).Get()), "get"));
    Require(Is(_ZNK7WebCore22HTMLFormControlElement10formMethodEv(Create(*document, ElementName::HTML_button).Get()), ""));
    Require(Is(_ZNK7WebCore22HTMLFormControlElement10formMethodEv(CreateWith(*document, ElementName::HTML_button, NodeName::formmethodAttr, String()).Get()), ""));
}

void TestEncodingTypes() {
    struct Case {
        std::u16string_view attribute;
        std::string_view type;
    };
    constexpr Case cases[] = {
        {u"", ""},
        {u"formenctype", "application/x-www-form-urlencoded"},
        {u"formenctype=Multipart/Form-Data", "multipart/form-data"},
        {u"formenctype=TEXT/plain", "text/plain"},
        {u"formenctype='text/plain '", "application/x-www-form-urlencoded"},
        {u"formenctype=text/plai", "application/x-www-form-urlencoded"},
        {u"formenctype='text&#15;plain'", "text/plain"},
        {u"formenctype='multipart&#15;form&#13;data'", "multipart/form-data"},
        {u"formenctype='text&#16;plain'", "application/x-www-form-urlencoded"},
        {u"formenctype=text\u012fplain", "application/x-www-form-urlencoded"},
        {u"formenctype=multipart/form-datax", "application/x-www-form-urlencoded"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<input id=input ").append(test.attribute).append(u">"));
        Require(Is(_ZNK7WebCore22HTMLFormControlElement11formEnctypeEv(ById(*document, "input")), test.type));
    }
    const auto document = Parse(u"");
    Require(Is(_ZNK7WebCore22HTMLFormControlElement11formEnctypeEv(CreateWith(*document, ElementName::HTML_button, NodeName::formenctypeAttr, String()).Get()), ""));
    Require(Is(_ZNK7WebCore22HTMLFormControlElement11formEnctypeEv(CreateWith(*document, ElementName::HTML_button, NodeName::formenctypeAttr, WtfAbi::MakeString(u"text/plain")).Get()), "text/plain"));
}

void TestFormAutofill() {
    const auto document = Parse(u"<form id=none></form><form id=off autocomplete=Off></form><form id=space autocomplete='off '></form><form id=near autocomplete=offs></form>");
    const AtomString* on = _ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*document, "none"));
    const AtomString* off = _ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*document, "off"));
    Require(Is(on->string, "on") && Is(off->string, "off"));
    Require(_ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*document, "space")) == on && _ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*document, "near")) == on);
    Require(_ZNK7WebCore15HTMLFormElement12autocompleteEv(CreateWith(*document, ElementName::HTML_form, NodeName::autocompleteAttr, String()).Get()) == on);
    Require(_ZNK7WebCore15HTMLFormElement12autocompleteEv(CreateWith(*document, ElementName::HTML_form, NodeName::autocompleteAttr, WtfAbi::MakeString(u"off")).Get()) == off);
    std::thread([&] {
        const auto own = Parse(u"<form id=none></form><form id=off autocomplete=Off></form>");
        const AtomString* ownOn = _ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*own, "none"));
        const AtomString* ownOff = _ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*own, "off"));
        Require(ownOn != on && ownOn->string.impl == WtfAbi::AtomFrom("on").impl && ownOff != off && ownOff->string.impl == WtfAbi::AtomFrom("off").impl);
    }).join();
    Require(_ZNK7WebCore15HTMLFormElement12autocompleteEv(ById(*document, "none")) == on && on->string.impl == WtfAbi::AtomFrom("on").impl);
}

void TestControlAutofill() {
    struct Case {
        std::u16string_view attribute;
        std::string_view value;
    };
    constexpr Case cases[] = {
        {u"", ""},
        {u"autocomplete", ""},
        {u"autocomplete=ON", "on"},
        {u"autocomplete=off", "off"},
        {u"autocomplete='off on'", ""},
        {u"type=hidden autocomplete=on", ""},
        {u"type=hidden autocomplete=off", ""},
        {u"type=hidden autocomplete=name", "name"},
        {u"autocomplete='  Section-A\tShipping&#10;Street-Address '", "section-a shipping street-address"},
        {u"autocomplete='section- name'", "section- name"},
        {u"autocomplete='section name'", ""},
        {u"autocomplete='x section-a name'", ""},
        {u"autocomplete='shipping section-a name'", ""},
        {u"autocomplete='section-a section-b name'", ""},
        {u"autocomplete='billing billing name'", ""},
        {u"autocomplete='home name'", ""},
        {u"autocomplete='home tel'", "home tel"},
        {u"autocomplete='section-a billing pager tel-national'", "section-a billing pager tel-national"},
        {u"autocomplete='section-a section-a billing pager tel'", ""},
        {u"autocomplete='home shipping tel'", ""},
        {u"autocomplete='section-a home shipping email'", ""},
        {u"autocomplete='section-a shipping home bday'", ""},
        {u"autocomplete='name x'", ""},
        {u"autocomplete=names", ""},
        {u"autocomplete=nam", ""},
        {u"autocomplete='homes tel'", ""},
        {u"autocomplete='shippin name'", ""},
        {u"autocomplete='sectiona name'", ""},
        {u"autocomplete='section-a on'", ""},
        {u"autocomplete='section-a off'", ""},
        {u"autocomplete='fax tel'", "fax tel"},
        {u"autocomplete='mobile email'", "mobile email"},
        {u"autocomplete='shipping work impp'", "shipping work impp"},
        {u"autocomplete='SECTION-ABCDEFGHIJKLMNOPQRSTUVWXYZABCDEFGHIJKLMNOPQRSTUVWXYZ Billing NAME'", "section-abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz billing name"},
        {u"autocomplete='Address-Level&#17;'", "address-level\x11"},
        {u"autocomplete='section-a shipping address-line&#17;'", "section-a shipping address-line\x11"},
        {u"autocomplete='address-level&#18;'", ""},
        {u"autocomplete='address-level&#33;'", ""},
        {u"autocomplete=na\u017fme", ""},
        {u"autocomplete='shipping\u00a0name'", ""},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<input id=input ").append(test.attribute).append(u">"));
        Require(Is(_ZNK7WebCore22HTMLFormControlElement12autocompleteEv(ById(*document, "input")), test.value));
    }
    constexpr std::string_view fields[] = {
        "additional-name", "address-level1", "address-level2", "address-level3", "address-level4", "address-line1", "address-line2",
        "address-line3", "bday", "bday-day", "bday-month", "bday-year", "cc-additional-name", "cc-csc", "cc-exp", "cc-exp-month", "cc-exp-year",
        "cc-family-name", "cc-given-name", "cc-name", "cc-number", "cc-type", "country", "country-name", "current-password", "email", "family-name",
        "given-name", "honorific-prefix", "honorific-suffix", "impp", "language", "name", "new-password", "nickname", "organization",
        "organization-title", "photo", "postal-code", "sex", "street-address", "tel", "tel-area-code", "tel-country-code", "tel-extension",
        "tel-local", "tel-local-prefix", "tel-local-suffix", "tel-national", "transaction-amount", "transaction-currency", "url", "username",
    };
    for (const std::string_view field : fields) {
        const auto document = Parse(u"");
        const auto select = CreateWith(*document, ElementName::HTML_select, NodeName::autocompleteAttr, WtfAbi::AtomFrom(field));
        Require(Is(_ZNK7WebCore22HTMLFormControlElement12autocompleteEv(select.Get()), field));
    }
}

void TestDisabledControls() {
    const auto document = Parse(u"<input id=plain><input id=disabled disabled><input id=readonly readonly><textarea id=area></textarea>"
                                u"<fieldset disabled><div><legend><input id=deeplegend></legend></div>text<legend><b><input id=first></b><fieldset><input id=nested></fieldset></legend>"
                                u"<legend><input id=second></legend><input id=inside><fieldset><legend><input id=inner></legend></fieldset></fieldset>"
                                u"<fieldset disabled><legend><fieldset disabled><legend><input id=allowed></legend><input id=denied></fieldset></legend></fieldset>"
                                u"<fieldset disabled><fieldset disabled><legend><input id=nearest></legend></fieldset></fieldset>"
                                u"<fieldset><input id=enabled></fieldset><div disabled><input id=div></div>");
    const auto isEnabled = [&](const char* id) {
        const Element* control = ById(*document, id);
        const bool isEditable = _ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(control);
        Require(_ZNK7WebCore22HTMLFormControlElement12willValidateEv(control) == isEditable);
        return isEditable;
    };
    for (const char* id : {"plain", "area", "first", "nested", "allowed", "nearest", "enabled", "div"}) Require(isEnabled(id));
    for (const char* id : {"disabled", "readonly", "deeplegend", "second", "inside", "inner", "denied"}) Require(!isEnabled(id));
    Require(_ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(CreateWith(*document, ElementName::HTML_input, NodeName::disabledAttr, String()).Get()));
    Require(_ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(CreateWith(*document, ElementName::HTML_input, NodeName::readonlyAttr, String()).Get()));

    const auto other = Parse(u"");
    const auto isEditableIn = [&](const Ref<Element>& parent) {
        const auto input = Create(*other, ElementName::HTML_input);
        Dom::ParserAppendChild(*parent, *input);
        return _ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv(input.Get());
    };
    Require(isEditableIn(CreateWith(*other, ElementName::HTML_fieldset, NodeName::disabledAttr, String())));
    Require(!isEditableIn(CreateWith(*other, ElementName::HTML_fieldset, NodeName::disabledAttr, WtfAbi::MakeString(u""))));
    const auto foreign = CreateSvg(*other, "fieldset");
    SetFirstAttribute(*foreign, NodeName::disabledAttr, WtfAbi::MakeString(u""));
    Require(isEditableIn(foreign));

    const auto disabled = CreateWith(*other, ElementName::HTML_fieldset, NodeName::disabledAttr, WtfAbi::MakeString(u""));
    const auto shape = CreateSvg(*other, "g");
    const auto foreignLegend = CreateSvg(*other, "legend");
    Dom::ParserAppendChild(*disabled, *shape);
    Dom::ParserAppendChild(*disabled, *foreignLegend);
    Require(!isEditableIn(shape) && !isEditableIn(foreignLegend));
}

void TestValidation() {
    struct Case {
        std::u16string_view markup;
        bool isValidated;
    };
    constexpr Case cases[] = {
        {u"<input id=x>", true},
        {u"<input id=x type=button>", false},
        {u"<input id=x type=checkbox>", true},
        {u"<input id=x type=file>", true},
        {u"<input id=x type=hidden>", false},
        {u"<input id=x type=image>", false},
        {u"<input id=x type=range>", true},
        {u"<input id=x type=reset>", false},
        {u"<input id=x type=submit>", true},
        {u"<input id=x type=submit disabled>", false},
        {u"<button id=x>", true},
        {u"<button id=x type=SUBMIT>", true},
        {u"<button id=x type=menu>", true},
        {u"<button id=x type=Reset>", false},
        {u"<button id=x type=button>", false},
        {u"<button id=x type=' reset'>", true},
        {u"<button id=x type='button '>", true},
        {u"<select id=x></select>", true},
        {u"<select id=x readonly></select>", false},
        {u"<textarea id=x></textarea>", true},
        {u"<fieldset id=x></fieldset>", false},
        {u"<output id=x></output>", false},
        {u"<keygen id=x>", false},
    };
    for (const Case& test : cases) {
        const auto document = Parse(test.markup);
        Require(_ZNK7WebCore22HTMLFormControlElement12willValidateEv(ById(*document, "x")) == test.isValidated);
    }
}

void TestTextAreaDefault() {
    const auto document = Parse(u"<textarea id=area>\n a&amp;<b>\u4e2d\r\n</textarea><textarea id=empty></textarea>");
    Require(Dom::UnitsOf(_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(ById(*document, "area")).impl) == u" a&<b>\u4e2d\n" && Is(_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(ById(*document, "empty")), ""));

    const auto area = Create(*document, ElementName::HTML_textarea);
    const auto inner = Create(*document, ElementName::HTML_b);
    Dom::ParserAppendChild(*inner, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"inner")));
    Dom::ParserAppendChild(*area, *inner);
    Require(Is(_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(area.Get()), ""));
    Dom::ParserAppendChild(*area, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"one ")));
    Dom::ParserAppendChild(*area, *Dom::CreateComment(*document, WtfAbi::MakeString(u"comment")));
    Dom::ParserAppendChild(*area, *Dom::CreateTextNode(*document, WtfAbi::MakeString(u"two")));
    Require(Is(_ZNK7WebCore19HTMLTextAreaElement12defaultValueEv(area.Get()), "one two"));
}

void TestLabels() {
    const auto document = Parse(u"<label id=first><b>x</b><input type=hidden><div><fieldset id=set><meter id=meter></meter></fieldset></div><input id=input></label>"
                                u"<label id=for for=input><select id=select></select></label><label id=empty for><input></label><label id=missing for=nothing><input></label>"
                                u"<label id=hidden for=hiddeninput></label><input id=hiddeninput type=hidden><label id=div for=set></label><label id=none>text</label>");
    const auto control = [&](const char* id) { return _ZNK7WebCore16HTMLLabelElement7controlEv(ById(*document, id)); };
    Require(control("first").Get() == ById(*document, "meter") && control("for").Get() == ById(*document, "input"));
    for (const char* id : {"empty", "missing", "hidden", "div", "none"}) Require(!control(id));

    const Element* input = ById(*document, "input");
    const auto count = input->refCountAndParentBit;
    {
        const auto held = control("for");
        Require(input->refCountAndParentBit != count);
    }
    Require(input->refCountAndParentBit == count);

    for (const std::string_view name : {"button", "input", "meter", "output", "progress", "select", "textarea"}) {
        const auto page = Parse(std::u16string(u"<label id=label for=x></label><").append(name.begin(), name.end()).append(u" id=x>"));
        Require(_ZNK7WebCore16HTMLLabelElement7controlEv(ById(*page, "label")).Get() == ById(*page, "x"));
    }
    for (const std::u16string_view text : {u"<label id=label for=x></label><keygen id=x>", u"<label id=label><keygen><input></label>"}) {
        const auto page = Parse(text);
        RequireThrows<std::runtime_error>([&] { _ZNK7WebCore16HTMLLabelElement7controlEv(ById(*page, "label")); });
    }

    const auto loose = CreateWith(*document, ElementName::HTML_label, NodeName::forAttr, WtfAbi::MakeString(u"input"));
    const auto child = Create(*document, ElementName::HTML_input);
    Dom::ParserAppendChild(*loose, *child);
    Require(!_ZNK7WebCore16HTMLLabelElement7controlEv(loose.Get()));
    const auto withoutValue = CreateWith(*document, ElementName::HTML_label, NodeName::forAttr, String());
    const auto foreign = CreateSvg(*document, "input");
    Dom::ParserAppendChild(*withoutValue, *foreign);
    Require(!_ZNK7WebCore16HTMLLabelElement7controlEv(withoutValue.Get()));
    const auto button = Create(*document, ElementName::HTML_button);
    Dom::ParserAppendChild(*foreign, *button);
    Require(_ZNK7WebCore16HTMLLabelElement7controlEv(withoutValue.Get()).Get() == button.Get());
}

void TestStops() {
    const auto document = Parse(u"<input id=input>");
    RequireStops(ById(*document, "input"),
        _ZNK7WebCore15HTMLFormElement6actionEv, _ZNK7WebCore15HTMLFormElement6methodEv, _ZNK7WebCore15HTMLFormElement12autocompleteEv,
        _ZNK7WebCore22HTMLFormControlElement10formActionEv, _ZNK7WebCore22HTMLFormControlElement11formEnctypeEv, _ZNK7WebCore22HTMLFormControlElement10formMethodEv,
        _ZNK7WebCore22HTMLFormControlElement12autocompleteEv, _ZNK7WebCore22HTMLFormControlElement12willValidateEv,
        _ZNK7WebCore26HTMLTextFormControlElement26isInnerTextElementEditableEv,
        _ZNK7WebCore19HTMLTextAreaElement12defaultValueEv,
        _ZNK7WebCore16HTMLLabelElement7controlEv);
}

}

int main() {
    return RunTests([] {
        TestActions();
        TestMethods();
        TestEncodingTypes();
        TestFormAutofill();
        TestControlAutofill();
        TestDisabledControls();
        TestValidation();
        TestTextAreaDefault();
        TestLabels();
        TestStops();
    });
}
