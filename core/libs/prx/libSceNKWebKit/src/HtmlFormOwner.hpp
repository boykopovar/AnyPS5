#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <unordered_map>
#include <unordered_set>

namespace NKWebKit::Dom {

using FormIdObservers = std::unordered_map<const StringImpl*, std::unordered_set<Element*>>;

bool IsFormAssociated(const Element& element);
bool IsAutocompleteOff(const Element& element);
Element* ClosestForm(const Element& element);
Element* FormOwnerOf(const Element& element);
unsigned CountListedElements(const Element& form);
void SetParserForm(Element& control, Element* form);

void FormControlInserted(Element& control);
void FormControlRemoved(Element& control);
void FormRemoved(const Element& form);
void FormIdChanged(Document& document, const StringImpl& id);
void FormAttributeChanged(Element& control, const StringImpl* oldId);
void ForgetFormOwner(Element& element);

FormIdObservers& FormIdObserversOf(Document& document);

}
