#pragma once

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace NKWebKit::Dom {

bool IsFormAssociated(const Element& element);
bool IsAutocompleteOff(const Element& element);
Element* ClosestForm(const Element& element);
Element* FormOwnerOf(const Element& element);
unsigned CountListedElements(const Element& form);
void SetParserForm(Element& control, Element* form);

class FormOwners {
public:
    void ControlCreated(Element& control, Element& form);
    void ControlInserted(Element& control);
    void FormRemoved(Element& form);
    void ControlRemoved(Element& control);
    void IdChanged(const StringImpl& id);
    void ElementDestroyed(Element& element);
    void MoveTo(FormOwners& destination, Element& element);

    Element* OwnerOf(const Element& control) const;
    std::vector<Element*> ControlsOf(const Element& form) const;

private:
    void setOwner(Element& control, Element* form);
    void observeId(Element& control);
    void stopObservingId(Element& control);

    std::unordered_map<const Element*, Element*> parserForms;
    std::unordered_map<const Element*, Element*> owners;
    std::unordered_map<const Element*, std::unordered_set<Element*>> controlsByForm;
    std::unordered_multimap<const StringImpl*, Element*> observersById;
};

FormOwners& FormOwnersOf(Document& document);

}
