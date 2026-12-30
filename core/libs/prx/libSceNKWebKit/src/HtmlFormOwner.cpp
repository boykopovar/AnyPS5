/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/FormAssociatedElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2010, 2012-2016 Apple Inc. All rights reserved.
 *           (C) 2006 Alexey Proskuryakov (ap@nypop.com)
 *
 * Derived from Source/WebCore/html/HTMLFormElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <vector>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

class FormOwners {
public:
    Element* FormOf(const Element& control) const {
        const auto form = forms.find(&control);
        return form == forms.end() ? nullptr : form->second;
    }

    std::vector<Element*> ControlsOf(const Element& form) const {
        const auto controls = controlsByForm.find(&form);
        return controls == controlsByForm.end() ? std::vector<Element*>{} : std::vector<Element*>(controls->second.begin(), controls->second.end());
    }

    void SetForm(Element& control, Element* form) {
        const auto current = forms.find(&control);
        if (current != forms.end()) {
            if (current->second == form) return;
            controlsByForm[current->second].erase(&control);
            forms.erase(current);
        }
        if (!form) return;
        forms.emplace(&control, form);
        controlsByForm[form].insert(&control);
    }

    void SetParserForm(const Element& control, Element& form) {
        parserForms[&control] = &form;
    }

    Element* TakeParserForm(const Element& control) {
        const auto form = parserForms.extract(&control);
        return form ? form.mapped() : nullptr;
    }

    void Forget(Element& element) {
        std::erase_if(parserForms, [&](const auto& entry) { return entry.first == &element || entry.second == &element; });
        SetForm(element, nullptr);
        if (const auto controls = controlsByForm.extract(&element)) {
            for (const Element* control : controls.mapped()) forms.erase(control);
        }
    }

private:
    std::unordered_map<const Element*, Element*> parserForms;
    std::unordered_map<const Element*, Element*> forms;
    std::unordered_map<const Element*, std::unordered_set<Element*>> controlsByForm;
};

FormOwners& Owners() {
    static auto& owners = *new FormOwners;
    return owners;
}

const Node& RootOf(const Node& node) {
    const Node* root = &node;
    while (root->parentNode) root = root->parentNode;
    return *root;
}

const Element& RootElementOf(const Element& element) {
    const Element* root = &element;
    while (const Element* parent = ParentElement(*root)) root = parent;
    return *root;
}

bool IsInside(const Node& node, const Node& ancestor) {
    for (const Node* parent = node.parentNode; parent; parent = parent->parentNode) {
        if (parent == &ancestor) return true;
    }
    return false;
}

Element* FindForm(const Element& control, Element* currentForm) {
    const StringImpl* id = AttributeValue(control, NodeName::formAttr);
    if (id && HasFlag(control, NodeFlagIsConnected)) {
        Element* candidate = ElementById(*control.treeScope, *id);
        if (!candidate || !HasElementName(*candidate, ElementName::HTML_form)) return nullptr;
        if (&RootOf(control) == control.treeScope->rootNode) return candidate;
    }
    return currentForm ? currentForm : ClosestForm(control);
}

void ResetForm(Element& control) {
    Owners().SetForm(control, FindForm(control, Owners().FormOf(control)));
}

bool IsListed(const Element& control) {
    if (HasElementName(control, ElementName::HTML_keygen)) {
        if (Preferences::WasKeygenElementEnabled()) NotImplemented_nid_no_patch("WebCore::RuntimeEnabledFeatures::keygenElementEnabled");
        return false;
    }
    return !HasElementName(control, ElementName::HTML_input) || InputTypeOf(control) != InputType::Image;
}

void ObserveFormId(Element& control) {
    if (const StringImpl* id = AttributeValue(control, NodeName::formAttr)) FormIdObserversOf(DocumentOf(control))[id].insert(&control);
}

void StopObservingFormId(Element& control, const StringImpl* id) {
    if (!id) return;
    FormIdObservers& observers = FormIdObserversOf(DocumentOf(control));
    const auto controls = observers.find(id);
    if (controls == observers.end()) return;
    controls->second.erase(&control);
    if (controls->second.empty()) observers.erase(controls);
}

}

bool IsFormAssociated(const Element& element) {
    switch (ElementNameOf(element)) {
    case ElementName::HTML_button:
    case ElementName::HTML_fieldset:
    case ElementName::HTML_input:
    case ElementName::HTML_keygen:
    case ElementName::HTML_object:
    case ElementName::HTML_output:
    case ElementName::HTML_select:
    case ElementName::HTML_textarea:
        return true;
    default:
        return false;
    }
}

bool IsAutocompleteOff(const Element& element) {
    return WtfAbi::EqualsLettersIgnoringAsciiCase(AttributeValue(element, NodeName::autocompleteAttr), "off");
}

Element* ClosestForm(const Element& element) {
    Element* ancestor = ParentElement(element);
    while (ancestor && !HasElementName(*ancestor, ElementName::HTML_form)) ancestor = ParentElement(*ancestor);
    return ancestor;
}

Element* FormOwnerOf(const Element& element) {
    return Owners().FormOf(element);
}

unsigned CountListedElements(const Element& form) {
    return static_cast<unsigned>(std::ranges::count_if(Owners().ControlsOf(form), [](const Element* control) { return IsListed(*control); }));
}

void SetParserForm(Element& control, Element* form) {
    if (form && IsFormAssociated(control) && ParserEnvironmentOf(DocumentOf(control)).hasBrowsingContext) Owners().SetParserForm(control, *form);
}

void FormControlInserted(Element& control) {
    if (Element* parserForm = Owners().TakeParserForm(control); parserForm && HasFlag(*parserForm, NodeFlagIsConnected)) Owners().SetForm(control, parserForm);
    const Element* form = FormOwnerOf(control);
    if (form && &RootElementOf(control) != &RootElementOf(*form)) Owners().SetForm(control, nullptr);
    if (HasFlag(control, NodeFlagIsConnected)) ObserveFormId(control);
    ResetForm(control);
}

void FormControlRemoved(Element& control) {
    StopObservingFormId(control, AttributeValue(control, NodeName::formAttr));
    const Element* form = FormOwnerOf(control);
    if (form && &RootOf(control) != &RootOf(*form)) Owners().SetForm(control, nullptr);
}

void FormRemoved(const Element& form) {
    for (Element* control : Owners().ControlsOf(form)) {
        if (IsInside(*control, form)) StopObservingFormId(*control, AttributeValue(*control, NodeName::formAttr));
        else if (&RootOf(*control) != &RootOf(form)) Owners().SetForm(*control, nullptr);
    }
}

void FormIdChanged(Document& document, const StringImpl& id) {
    const FormIdObservers& observers = FormIdObserversOf(document);
    const auto controls = observers.find(&id);
    if (controls == observers.end()) return;
    for (Element* control : controls->second) ResetForm(*control);
}

void FormAttributeChanged(Element& control, const StringImpl* oldId) {
    StopObservingFormId(control, oldId);
    if (AttributeValue(control, NodeName::formAttr)) ResetForm(control);
    else Owners().SetForm(control, ClosestForm(control));
    if (HasFlag(control, NodeFlagIsConnected)) ObserveFormId(control);
}

void ForgetFormOwner(Element& element) {
    Owners().Forget(element);
}

}
