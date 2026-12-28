#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/tests/ElementTestSupport.hpp"

#include <initializer_list>
#include <thread>
#include <vector>

namespace {

using namespace NKWebKit::ElementTests;
using namespace NKWebKit;

struct Owner {
    std::string_view control;
    std::string_view form;
};

struct Page {
    std::u16string_view text;
    std::initializer_list<Owner> owners;
};

const Element* FirstNamed(const Node& root, ElementName name) {
    const Node* node = &root;
    while (node && !Dom::HasElementName(*node, name)) node = Dom::NextInTree(*node, &root);
    Require(node != nullptr);
    return static_cast<const Element*>(node);
}

void TestOwners() {
    const Page pages[] = {
        {u"<form id=f><input id=a><div><select id=b></select></div></form><input id=c>", {{"a", "f"}, {"b", "f"}, {"c", ""}}},
        {u"<table><form id=f><tr><td><input id=a></table><input id=b>", {{"a", "f"}, {"b", "f"}}},
        {u"<table><form id=f><tr><td><b><p><input id=a></b></table>", {{"a", ""}}},
        {u"<form id=f><b><p><input id=a></b></form>", {{"a", "f"}}},
        {u"<form id=f><input id=a form=g><input id=b form=none><input id=c form><input id=d form=p><p id=p></form><form id=g></form>", {{"a", "g"}, {"b", ""}, {"c", ""}, {"d", ""}}},
        {u"<input id=a form=f><form id=f name=one></form><table><form id=f></form></table>", {{"a", "f"}}},
        {u"<form id=f></form><input id=a form=f><input id=b form=F><body id=f>", {{"a", ""}, {"b", ""}}},
        {u"<!DOCTYPE html><form id=f><button id=a></button><fieldset id=b></fieldset><input id=c type=image><object id=d></object><output id=e></output><select id=s></select><textarea id=t></textarea><meter id=m></meter><keygen id=k></form>",
            {{"a", "f"}, {"b", "f"}, {"c", "f"}, {"d", "f"}, {"e", "f"}, {"s", "f"}, {"t", "f"}, {"m", ""}, {"k", "f"}}},
        {u"<table><form id=f><tr><td><svg><foreignObject><input id=a></foreignObject></svg><keygen id=k></table>", {{"a", "f"}, {"k", "f"}}},
        {u"<form id=f></form><input id=a>", {{"a", ""}}},
        {u"<form id=f><div></form><table><form id=g><tr><td><input id=a></table>", {{"a", "g"}}},
        {u"<form id=f><b><button id=a form=x></button></b></form><input id=b form=x><p><form id=x></form>", {{"a", "x"}, {"b", "x"}}},
    };
    for (const Page& page : pages) {
        const auto document = Parse(page.text);
        for (const Owner& owner : page.owners) {
            const Element* form = Dom::FormOwnerOf(*ById(*document, owner.control));
            Require(owner.form.empty() ? !form : form == ById(*document, owner.form));
        }
    }
}

void TestWithoutBrowsingContext() {
    const auto document = Parse(u"<form id=g><input id=b></form><table><form id=f><tr><td><input id=a></table>", {false, false});
    Require(!Dom::FormOwnerOf(*ById(*document, "a")) && Dom::FormOwnerOf(*ById(*document, "b")) == ById(*document, "g"));
}

void TestTemplates() {
    const auto document = Parse(u"<table><form id=f><tr><td><template><input><form><select></select></form></template></table>");
    const auto& holder = static_cast<const HTMLTemplateElement&>(*FirstNamed(*document, ElementName::HTML_template_));
    Require(!Dom::FormOwnerOf(*FirstNamed(*holder.content, ElementName::HTML_input)));
    Require(Dom::FormOwnerOf(*FirstNamed(*holder.content, ElementName::HTML_select)) == FirstNamed(*holder.content, ElementName::HTML_form));
}

void TestChanges() {
    const auto document = Parse(u"<div id=root><form id=f><p id=p><input id=a></p></form><p id=q></p></div>");
    Element* root = ById(*document, "root");
    Element* paragraph = ById(*document, "p");
    Element* other = ById(*document, "q");
    const Ref<Element> form(ById(*document, "f"));
    const Ref<Element> input(ById(*document, "a"));
    const auto named = CreateWith(*document, ElementName::HTML_select, NodeName::formAttr, WtfAbi::MakeString(u"f"));
    Require(!Dom::FormOwnerOf(*named));
    Dom::ParserAppendChild(*other, *named);
    Require(Dom::FormOwnerOf(*named) == form.Get() && Dom::FormOwnerOf(*input) == form.Get());

    const auto front = CreateWith(*document, ElementName::HTML_b, NodeName::idAttr, WtfAbi::MakeString(u"f"));
    Dom::ParserInsertBefore(*root, *front, *form);
    Require(!Dom::FormOwnerOf(*named) && Dom::FormOwnerOf(*input) == form.Get());
    Dom::ParserRemoveChild(*root, *front);
    Require(Dom::FormOwnerOf(*named) == form.Get() && _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 2);

    Dom::ParserRemoveChild(*root, *form);
    Require(!Dom::FormOwnerOf(*named) && Dom::FormOwnerOf(*input) == form.Get() && _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 1);
    Dom::ParserAppendChild(*root, *form);
    Require(Dom::FormOwnerOf(*named) == form.Get() && Dom::FormOwnerOf(*input) == form.Get());

    Dom::ParserRemoveChild(*paragraph, *input);
    Require(!Dom::FormOwnerOf(*input) && _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 1);
    Dom::ParserAppendChild(*other, *input);
    Require(!Dom::FormOwnerOf(*input));
    Dom::ParserRemoveChild(*other, *input);
    Dom::ParserAppendChild(*paragraph, *input);
    Require(Dom::FormOwnerOf(*input) == form.Get());

    Dom::ParserRemoveChild(*other, *named);
    Require(!Dom::FormOwnerOf(*named));
    Dom::ParserAppendChild(*form, *named);
    Dom::ParserRemoveChild(*root, *form);
    Require(Dom::FormOwnerOf(*named) == form.Get());
    Dom::ParserRemoveChild(*form, *named);
    Require(!Dom::FormOwnerOf(*named));
}

void TestRemovalWithSecondForm() {
    const auto document = Parse(u"<div id=root><form id=x></form><form><input id=a form=x></form></div><form id=x></form>");
    const Ref<Element> root(ById(*document, "root"));
    Element* form = ById(*document, "x");
    const Element* input = ById(*document, "a");
    Require(Dom::FormOwnerOf(*input) == form);
    Dom::ParserRemoveChild(*root->parentNode, *root);
    Require(Dom::FormOwnerOf(*input) == form && ById(*document, "x") != form);

    const auto holder = Create(*document, ElementName::HTML_div);
    Dom::ParserAppendChild(*holder, *root);
    Require(Dom::FormOwnerOf(*input) == form);
    Dom::ParserRemoveChild(*root, *form);
    Dom::ParserAppendChild(*Dom::BodyOf(*document), *CreateWith(*document, ElementName::HTML_b, NodeName::idAttr, WtfAbi::MakeString(u"x")));
    Require(!Dom::FormOwnerOf(*input));
}

void TestDetachedTrees() {
    const auto document = Parse(u"<div id=root><form id=f></form></div><p id=late></p>");
    Element* root = ById(*document, "root");
    const auto tree = Create(*document, ElementName::HTML_div);
    const auto form = Create(*document, ElementName::HTML_form);
    const auto named = CreateWith(*document, ElementName::HTML_input, NodeName::formAttr, WtfAbi::MakeString(u"x"));
    Dom::ParserAppendChild(*tree, *form);
    Dom::ParserAppendChild(*form, *named);
    Require(Dom::FormOwnerOf(*named) == form.Get());
    Dom::ParserAppendChild(*root, *tree);
    Require(!Dom::FormOwnerOf(*named));
    Dom::ParserRemoveChild(*root, *tree);
    Dom::ParserAppendChild(*root, *CreateWith(*document, ElementName::HTML_b, NodeName::idAttr, WtfAbi::MakeString(u"x")));
    Require(!Dom::FormOwnerOf(*named));

    const auto beside = Create(*document, ElementName::HTML_input);
    Dom::SetParserForm(*beside, form.Get());
    Dom::ParserAppendChild(*tree, *beside);
    const auto away = Create(*document, ElementName::HTML_input);
    Dom::SetParserForm(*away, ById(*document, "f"));
    Dom::ParserAppendChild(*tree, *away);
    Require(!Dom::FormOwnerOf(*beside) && !Dom::FormOwnerOf(*away));
}

void TestObservers() {
    for (const bool isFirstRemoved : {false, true}) {
        const auto document = Parse(u"<p id=p><input id=a form=x><input id=b form=x></p>");
        Element* paragraph = ById(*document, "p");
        Dom::ParserRemoveChild(*paragraph, *ById(*document, isFirstRemoved ? "a" : "b"));
        const auto form = CreateWith(*document, ElementName::HTML_form, NodeName::idAttr, WtfAbi::MakeString(u"x"));
        Dom::ParserAppendChild(*paragraph, *form);
        Require(Dom::FormOwnerOf(*ById(*document, isFirstRemoved ? "b" : "a")) == form.Get());
    }
}

void TestFormOfTheParser() {
    const auto document = Parse(u"<div id=root><table><form id=f><tr><td><input id=a></table></div>");
    const Ref<Element> form(ById(*document, "f"));
    const Ref<Element> input(ById(*document, "a"));
    const Ref<Element> root(ById(*document, "root"));
    const Ref<ContainerNode> body(root->parentNode);
    Dom::ParserRemoveChild(*body, *root);
    Require(Dom::FormOwnerOf(*input) == form.Get());
    Dom::ParserAppendChild(*body, *root);
    Require(Dom::FormOwnerOf(*input) == form.Get());
    Dom::ParserRemoveChild(*form->parentNode, *form);
    Require(!Dom::FormOwnerOf(*input));
}

void TestDestroyedForm() {
    const auto document = Parse(u"");
    const auto input = Create(*document, ElementName::HTML_input);
    {
        const auto form = Create(*document, ElementName::HTML_form);
        Dom::ParserAppendChild(*form, *input);
        Require(Dom::FormOwnerOf(*input) == form.Get());
    }
    Require(!Dom::FormOwnerOf(*input) && !input->parentNode);

    const auto body = Create(*document, ElementName::HTML_body);
    const auto form = Create(*document, ElementName::HTML_form);
    Dom::ParserAppendChild(*body, *form);
    {
        const auto control = Create(*document, ElementName::HTML_button);
        Dom::ParserAppendChild(*form, *control);
        Require(_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 1);
        Dom::ParserRemoveChild(*form, *control);
    }
    Require(!_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()));

    Ref<Element> survivor;
    {
        const auto page = Parse(u"<div id=root><table><form id=f><tr><td><input></table><input id=b form=f></div>");
        const Ref<Element> root(ById(*page, "root"));
        survivor = Ref<Element>(ById(*page, "f"));
        const Element* last = ById(*page, "b");
        Dom::ParserInsertBefore(*root, *CreateWith(*page, ElementName::HTML_input, NodeName::formAttr, WtfAbi::MakeString(u"f")), *root->firstChild);
        Require(_ZNK7WebCore15HTMLFormElement6lengthEv(survivor.Get()) == 3);
        Dom::ParserRemoveChild(*root->parentNode, *root);
        Require(_ZNK7WebCore15HTMLFormElement6lengthEv(survivor.Get()) == 2 && !Dom::FormOwnerOf(*last));
    }
    Require(!_ZNK7WebCore15HTMLFormElement6lengthEv(survivor.Get()));

    const auto page = Parse(u"<form id=f></form><p id=p></p>");
    Dom::SetParserForm(*Create(*page, ElementName::HTML_input), ById(*page, "f"));
    for (int count = 0; count < 64; ++count) {
        const auto next = Create(*page, ElementName::HTML_input);
        Dom::ParserAppendChild(*ById(*page, "p"), *next);
        Require(!Dom::FormOwnerOf(*next));
    }
    const auto waiting = Create(*page, ElementName::HTML_input);
    Dom::SetParserForm(*waiting, Create(*page, ElementName::HTML_form).Get());
    for (int count = 0; count < 64; ++count) Dom::ParserAppendChild(*ById(*page, "p")->parentNode, *Create(*page, ElementName::HTML_form));
    Dom::ParserAppendChild(*ById(*page, "p"), *waiting);
    Require(!Dom::FormOwnerOf(*waiting));

    const auto unused = Create(*document, ElementName::HTML_input);
    Dom::SetParserForm(*unused, Create(*document, ElementName::HTML_form).Get());
    Dom::ParserAppendChild(*form, *unused);
    Require(Dom::FormOwnerOf(*unused) == form.Get());
}

void TestOtherDocument() {
    const auto first = Parse(u"<form id=f><input id=a></form>");
    const auto second = Parse(u"<p id=p></p>");
    const Ref<Element> form(ById(*first, "f"));
    const Element* input = ById(*first, "a");
    Dom::ParserRemoveChild(*form->parentNode, *form);
    Dom::ParserAppendChild(*ById(*second, "p"), *form);
    Require(Dom::FormOwnerOf(*input) == form.Get() && &Dom::DocumentOf(*input) == second.Get());
    Require(_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == 1);

    const auto third = Parse(u"<div id=root><table><form id=f><tr><td><input id=a></table></div>");
    const Ref<Element> root(ById(*third, "root"));
    const Element* control = ById(*third, "a");
    const Element* parserForm = ById(*third, "f");
    Dom::ParserRemoveChild(*root->parentNode, *root);
    Dom::ParserAppendChild(*ById(*second, "p"), *root);
    Require(Dom::FormOwnerOf(*control) == parserForm && _ZNK7WebCore15HTMLFormElement6lengthEv(parserForm) == 1);

    const auto fourth = Parse(u"<p id=p><input id=a form=x></p>");
    const Ref<Element> named(ById(*fourth, "a"));
    Dom::ParserRemoveChild(*named->parentNode, *named);
    Dom::ParserAppendChild(*ById(*second, "p"), *named);
    Dom::ParserAppendChild(*ById(*fourth, "p"), *CreateWith(*fourth, ElementName::HTML_form, NodeName::idAttr, WtfAbi::MakeString(u"x")));
    Require(!Dom::FormOwnerOf(*named));
    const auto formOfSecond = CreateWith(*second, ElementName::HTML_form, NodeName::idAttr, WtfAbi::MakeString(u"x"));
    Dom::ParserAppendChild(*ById(*second, "p"), *formOfSecond);
    Require(Dom::FormOwnerOf(*named) == formOfSecond.Get());
}

struct SeparatedPair {
    Ref<Element> form;
    Ref<Element> input;
};

SeparatedPair Separate(Document& document) {
    const Ref<Element> root(ById(document, "root"));
    SeparatedPair pair{Ref<Element>(ById(document, "f")), Ref<Element>(ById(document, "a"))};
    Dom::ParserRemoveChild(*root->parentNode, *root);
    return pair;
}

void TestSeparateMoves() {
    constexpr std::u16string_view Text = u"<div id=root><table><form id=f><tr><td><input id=a></table></div>";
    for (const bool isFormMoved : {false, true}) {
        for (const bool isFormReleasedFirst : {false, true}) {
            const auto first = Parse(Text);
            const auto second = Parse(u"");
            auto [form, input] = Separate(*first);
            Require(!form->parentNode && !input->parentNode && Dom::FormOwnerOf(*input) == form.Get());
            auto holder = Create(*second, ElementName::HTML_div);
            Dom::ParserAppendChild(*holder, isFormMoved ? *form : *input);
            Require(Dom::FormOwnerOf(*input) == (isFormMoved ? form.Get() : nullptr) && _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == (isFormMoved ? 1 : 0));
            holder = nullptr;
            if (isFormReleasedFirst) {
                form = nullptr;
                Require(!Dom::FormOwnerOf(*input));
            } else {
                input = nullptr;
                Require(!_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()));
            }
        }
    }

    for (const bool isFragment : {false, true}) {
        const auto first = Parse(Text);
        const auto second = Parse(u"");
        const auto [form, input] = Separate(*first);
        const Ref<ContainerNode> holder = isFragment ? Dom::CreateDocumentFragment(*second) : Ref<ContainerNode>(Create(*second, ElementName::HTML_div).Get());
        Dom::ParserAppendChild(*holder, *form);
        Dom::ParserAppendChild(*holder, *input);
        Require(Dom::FormOwnerOf(*input) == (isFragment ? nullptr : form.Get()) && _ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == (isFragment ? 0 : 1));
    }
}

void TestDocumentOfOtherThread() {
    Ref<Document> document;
    std::thread([&] { document = Parse(u"<form><input><input><input><input></form>"); }).join();
    document = nullptr;
    const auto next = Parse(u"");
    std::vector<Ref<Element>> inputs;
    for (int count = 0; count < 64; ++count) {
        inputs.push_back(Create(*next, ElementName::HTML_input));
        Require(!Dom::FormOwnerOf(*inputs.back()));
    }
}

void TestManyControls() {
    constexpr unsigned Count = 200000;
    std::u16string text = u"<form id=f></form>";
    for (unsigned index = 0; index < Count; ++index) text += u"<input form=f>";
    auto document = Parse(text);
    const Ref<Element> form(ById(*document, "f"));
    Require(_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()) == Count);
    document = nullptr;
    Require(!_ZNK7WebCore15HTMLFormElement6lengthEv(form.Get()));
}

void TestLength() {
    const auto document = Parse(
        u"<form id=f><button></button><fieldset><legend></legend></fieldset><input><input type=IMAGE><input type=hidden><object></object><output></output><select><option></select><textarea></textarea>"
        u"<label></label><meter></meter><progress></progress><img></form><input form=f><form id=empty></form>");
    Require(_ZNK7WebCore15HTMLFormElement6lengthEv(ById(*document, "f")) == 9 && !_ZNK7WebCore15HTMLFormElement6lengthEv(ById(*document, "empty")));
}

void TestLegendAndLabel() {
    const auto document = Parse(
        u"<form id=f><fieldset><legend id=a></legend><p><legend id=b></legend></p></fieldset><legend id=c></legend><label id=d><input></label><label id=e><meter></meter></label><label id=g for=x></label><label id=h></label></form>"
        u"<select id=x></select><label id=i for=y></label><button id=y form=f></button><fieldset><legend id=j></legend></fieldset><form><object><legend id=k></legend></object><fieldset form=f><legend id=l></legend></fieldset></form>");
    const Element* form = ById(*document, "f");
    const auto legend = [&](std::string_view id) { return _ZNK7WebCore17HTMLLegendElement4formEv(ById(*document, id)); };
    const auto label = [&](std::string_view id) { return _ZNK7WebCore16HTMLLabelElement4formEv(ById(*document, id)); };
    Require(legend("a") == form && !legend("b") && !legend("c") && !legend("j") && !legend("k") && legend("l") == form);
    Require(label("d") == form && !label("e") && !label("g") && !label("h") && label("i") == form);
    Require(!_ZNK7WebCore17HTMLLegendElement4formEv(Create(*document, ElementName::HTML_legend).Get()));
}

void TestAutocomplete() {
    struct Case {
        std::u16string_view attributes;
        bool isAllowed;
        std::string_view name;
        std::string_view value;
        bool isAllowedInOffForm;
        std::string_view nameInOffForm;
    };
    constexpr Case cases[] = {
        {u"", true, "on", "", false, "off"},
        {u"autocomplete=''", true, "on", "", false, "off"},
        {u"autocomplete=off", false, "off", "off", false, "off"},
        {u"autocomplete=OFF", false, "off", "off", false, "off"},
        {u"autocomplete=on", true, "on", "on", true, "on"},
        {u"autocomplete=' off'", true, "off", "off", true, "off"},
        {u"autocomplete=' '", true, "on", "", true, "off"},
        {u"autocomplete='Shipping Home TEL'", true, "tel", "shipping home tel", true, "tel"},
        {u"autocomplete='x tel'", true, "on", "", true, "off"},
        {u"type=hidden", true, "", "", false, ""},
        {u"type=hidden autocomplete=off", false, "", "", false, ""},
        {u"type=hidden autocomplete=email", true, "email", "email", true, "email"},
    };
    for (const Case& test : cases) {
        const auto document = Parse(std::u16string(u"<input id=a ").append(test.attributes).append(u"><form autocomplete=Off><input id=b ").append(test.attributes).append(u"></form><form autocomplete='off '><input id=c ").append(test.attributes).append(u"></form>"));
        for (const std::string_view id : {"a", "b", "c"}) {
            const bool isOff = id == "b";
            const Element* input = ById(*document, id);
            Require(_ZNK7WebCore16HTMLInputElement18shouldAutocompleteEv(input) == (isOff ? test.isAllowedInOffForm : test.isAllowed));
            const AutofillData data = _ZNK7WebCore22HTMLFormControlElement12autofillDataEv(input);
            Require(Is(data.fieldName.string, isOff ? test.nameInOffForm : test.name) && Is(data.idlExposedValue, test.value));
            Require(data.fieldName.string.impl == WtfAbi::AtomFrom(isOff ? test.nameInOffForm : test.name).impl);
        }
    }
}

void TestTypeOfAButton() {
    const auto document = Parse(u"<button id=a type=hidden></button>");
    Require(Is(_ZNK7WebCore22HTMLFormControlElement12autofillDataEv(ById(*document, "a")).fieldName.string, "on"));
}

void TestKeygen() {
    const auto document = Parse(u"<form id=f autocomplete=off><keygen id=k><input></form><form id=g><input></form><table><form id=h><tr><td><keygen></table>");
    const auto length = [&](std::string_view id) { return _ZNK7WebCore15HTMLFormElement6lengthEv(ById(*document, id)); };
    const void* preferences = WKPreferencesCreate();
    const void* otherFeature = WKStringCreateWithUTF8CString("UndoManagerAPIEnabled");
    WKPreferencesSetInternalDebugFeatureForKey(preferences, true, otherFeature);
    WKRelease(otherFeature);
    WKPreferencesSetKeygenElementEnabled(preferences, false);
    Require(length("f") == 1 && length("g") == 1 && !length("h"));
    WKPreferencesSetKeygenElementEnabled(preferences, true);
    WKPreferencesSetKeygenElementEnabled(preferences, false);
    WKRelease(preferences);
    for (const std::string_view id : {"f", "h"}) RequireThrows<std::runtime_error>([&] { length(id); });
    Require(length("g") == 1 && Is(_ZNK7WebCore22HTMLFormControlElement12autofillDataEv(ById(*document, "k")).fieldName.string, "off"));
}

void TestStops() {
    const auto document = Parse(u"<form id=form><fieldset><legend id=legend></legend></fieldset><label id=label><input id=input></label></form>");
    RequireStops(ById(*document, "form"), _ZNK7WebCore15HTMLFormElement6lengthEv);
    RequireStops(ById(*document, "legend"), _ZNK7WebCore17HTMLLegendElement4formEv);
    RequireStops(ById(*document, "label"), _ZNK7WebCore16HTMLLabelElement4formEv);
    RequireStops(ById(*document, "input"), _ZNK7WebCore16HTMLInputElement18shouldAutocompleteEv, _ZNK7WebCore22HTMLFormControlElement12autofillDataEv);
}

void Tests() {
    TestOwners();
    TestWithoutBrowsingContext();
    TestTemplates();
    TestChanges();
    TestRemovalWithSecondForm();
    TestDetachedTrees();
    TestObservers();
    TestFormOfTheParser();
    TestDestroyedForm();
    TestOtherDocument();
    TestSeparateMoves();
    TestDocumentOfOtherThread();
    TestManyControls();
    TestLength();
    TestLegendAndLabel();
    TestAutocomplete();
    TestTypeOfAButton();
    TestStops();
    TestKeygen();
}

}

int main() {
    return RunTests(Tests);
}
