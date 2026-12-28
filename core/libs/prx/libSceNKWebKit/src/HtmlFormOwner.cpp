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

#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

const Node& RootOf(const Node& node) {
    const Node* root = &node;
    while (root->parentNode) root = root->parentNode;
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

bool IsListed(const Element& control) {
    return !HasElementName(control, ElementName::HTML_input) || InputTypeOf(control) != InputType::Image;
}

}

bool IsFormAssociated(const Element& element) {
    switch (ElementNameOf(element)) {
    case ElementName::HTML_button:
    case ElementName::HTML_fieldset:
    case ElementName::HTML_input:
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
    return FormOwnersOf(DocumentOf(element)).OwnerOf(element);
}

unsigned CountListedElements(const Element& form) {
    return static_cast<unsigned>(std::ranges::count_if(FormOwnersOf(DocumentOf(form)).ControlsOf(form), [](const Element* control) { return IsListed(*control); }));
}

void SetParserForm(Element& control, Element* form) {
    Document& document = DocumentOf(control);
    if (form && IsFormAssociated(control) && ParserEnvironmentOf(document).hasBrowsingContext) FormOwnersOf(document).ControlCreated(control, *form);
}

void FormOwners::ControlCreated(Element& control, Element& form) {
    parserForms[&control] = &form;
}

void FormOwners::ControlInserted(Element& control) {
    if (const auto parserForm = parserForms.extract(&control); parserForm && HasFlag(*parserForm.mapped(), NodeFlagIsConnected)) setOwner(control, parserForm.mapped());
    const Element* form = OwnerOf(control);
    if (form && &RootOf(control) != &RootOf(*form)) setOwner(control, nullptr);
    if (HasFlag(control, NodeFlagIsConnected)) observeId(control);
    setOwner(control, FindForm(control, OwnerOf(control)));
}

void FormOwners::FormRemoved(Element& form) {
    for (Element* control : ControlsOf(form)) {
        if (IsInside(*control, form)) stopObservingId(*control);
        else if (&RootOf(*control) != &RootOf(form)) setOwner(*control, nullptr);
    }
}

void FormOwners::ControlRemoved(Element& control) {
    stopObservingId(control);
    const Element* form = OwnerOf(control);
    if (form && &RootOf(control) != &RootOf(*form)) setOwner(control, nullptr);
}

void FormOwners::IdChanged(const StringImpl& id) {
    const auto [first, last] = observersById.equal_range(&id);
    for (auto observer = first; observer != last; ++observer) setOwner(*observer->second, FindForm(*observer->second, OwnerOf(*observer->second)));
}

void FormOwners::ElementDestroyed(Element& element) {
    std::erase_if(parserForms, [&](const auto& entry) { return entry.first == &element || entry.second == &element; });
    stopObservingId(element);
    setOwner(element, nullptr);
    if (const auto controls = controlsByForm.extract(&element)) {
        for (const Element* control : controls.mapped()) owners.erase(control);
    }
}

void FormOwners::MoveTo(FormOwners& destination, Element& element) {
    parserForms.erase(&element);
    stopObservingId(element);
    destination.owners.insert(owners.extract(&element));
    destination.controlsByForm.insert(controlsByForm.extract(&element));
}

Element* FormOwners::OwnerOf(const Element& control) const {
    const auto owner = owners.find(&control);
    return owner == owners.end() ? nullptr : owner->second;
}

std::vector<Element*> FormOwners::ControlsOf(const Element& form) const {
    const auto controls = controlsByForm.find(&form);
    return controls == controlsByForm.end() ? std::vector<Element*>{} : std::vector<Element*>(controls->second.begin(), controls->second.end());
}

void FormOwners::setOwner(Element& control, Element* form) {
    const auto owner = owners.find(&control);
    if (owner != owners.end()) {
        if (owner->second == form) return;
        controlsByForm[owner->second].erase(&control);
        owners.erase(owner);
    }
    if (!form) return;
    owners.emplace(&control, form);
    controlsByForm[form].insert(&control);
}

void FormOwners::observeId(Element& control) {
    if (const StringImpl* id = AttributeValue(control, NodeName::formAttr)) observersById.emplace(id, &control);
}

void FormOwners::stopObservingId(Element& control) {
    const StringImpl* id = observersById.empty() ? nullptr : AttributeValue(control, NodeName::formAttr);
    if (!id) return;
    const auto [first, last] = observersById.equal_range(id);
    const auto observer = std::find_if(first, last, [&](const auto& entry) { return entry.second == &control; });
    if (observer != last) observersById.erase(observer);
}

}
