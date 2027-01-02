#pragma once

#include "prx/libSceNKWebKit/src/HtmlStackItem.hpp"

#include <cstddef>
#include <vector>

namespace NKWebKit::Html {

class FormattingElementList {
public:
    struct Bookmark {
        std::size_t index;
        bool hasBeenMoved;
    };

    bool IsEmpty() const { return entries.empty(); }
    std::size_t Size() const { return entries.size(); }
    StackItem& At(std::size_t index) { return entries[index]; }
    StackItem* Find(const Dom::Element& element);
    bool Contains(const Dom::Element& element) { return Find(element) != nullptr; }
    Dom::Element* ClosestInScope(ElementName elementName) const;

    void Append(StackItem item);
    void AppendMarker() { entries.emplace_back(); }
    void ClearToLastMarker();
    void Remove(const Dom::Element& element);

    Bookmark BookmarkFor(const Dom::Element& element);
    void MoveBookmarkAfter(Bookmark& bookmark, const StackItem& entry) const;
    void SwapTo(const Dom::Element& oldElement, StackItem newItem, const Bookmark& bookmark);

private:
    void ensureNoahsArkCondition(const StackItem& newItem);

    std::vector<StackItem> entries;
};

}
