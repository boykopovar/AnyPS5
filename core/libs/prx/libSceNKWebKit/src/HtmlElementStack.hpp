#pragma once

#include "prx/libSceNKWebKit/src/HtmlStackItem.hpp"

#include <cstddef>
#include <list>

namespace NKWebKit::Html {

class ElementStack {
public:
    using Record = std::list<StackItem>::iterator;

    std::size_t Depth() const { return items.size(); }
    bool IsEmpty() const { return items.empty(); }
    bool HasOnlyOneElement() const { return items.size() == 1; }
    bool HasBodyElement() const { return bodyElement != nullptr; }
    StackItem& Top();
    StackItem* OneBelowTop();
    Dom::Element& HtmlElement() const { return items.back().Element(); }
    Dom::Element& BodyElement() const { return *bodyElement; }

    Record begin() { return items.begin(); }
    Record end() { return items.end(); }
    Record Find(const Dom::Element& element);
    Record Topmost(ElementName elementName);
    bool Contains(const Dom::Element& element) { return Find(element) != end(); }
    bool IsAbove(Record upper, Record lower);

    void Push(StackItem item);
    void PushBody(StackItem item);
    void InsertAbove(StackItem item, Record below);

    void Pop();
    void PopBody();
    void PopAll();
    void PopUntil(ElementName elementName);
    void PopUntilPopped(ElementName elementName);
    void PopUntil(const Dom::Element& element);
    void PopUntilPopped(const Dom::Element& element);
    void PopUntilNumberedHeaderPopped();
    void PopUntilTableScopeMarker();
    void PopUntilTableBodyScopeMarker();
    void PopUntilTableRowScopeMarker();
    void PopUntilForeignContentScopeMarker();
    void Remove(const Dom::Element& element);

    bool IsInScope(ElementName elementName) const;
    bool IsInScope(const Dom::Element& element) const;
    bool IsInListItemScope(ElementName elementName) const;
    bool IsInTableScope(ElementName elementName) const;
    bool IsInButtonScope(ElementName elementName) const;
    bool IsInSelectScope(ElementName elementName) const;
    bool HasNumberedHeaderInScope() const;
    bool HasTemplate() const;

    Record FurthestBlockFor(const Dom::Element& formattingElement);

private:
    std::list<StackItem> items;
    Dom::Element* bodyElement{nullptr};
};

}
