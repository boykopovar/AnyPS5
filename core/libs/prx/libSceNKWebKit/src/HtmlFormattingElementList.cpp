/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLFormattingElementList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL GOOGLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#include "prx/libSceNKWebKit/src/HtmlFormattingElementList.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit::Html {

namespace {

constexpr std::size_t NoahsArkCapacity = 3;

bool HaveMatchingNames(const StackItem& left, const StackItem& right) {
    if (left.GetElementName() != right.GetElementName()) return false;
    if (left.GetElementName() != ElementName::Unknown) return true;
    return Markup::NamesMatch(*left.Element().tagName, *right.Element().tagName);
}

bool HasEveryAttributeOf(const StackItem& candidate, const StackItem& newItem) {
    return std::all_of(newItem.Attributes().begin(), newItem.Attributes().end(), [&](const Dom::NewAttribute& attribute) {
        const Dom::NewAttribute* found = candidate.FindAttribute(attribute.name);
        return found && found->value.impl == attribute.value.impl;
    });
}

}

StackItem* FormattingElementList::Find(const Dom::Element& element) {
    const auto found = std::find_if(entries.rbegin(), entries.rend(), [&](const StackItem& entry) { return !entry.IsNull() && &entry.Element() == &element; });
    return found == entries.rend() ? nullptr : &*found;
}

Dom::Element* FormattingElementList::ClosestInScope(ElementName elementName) const {
    for (auto entry = entries.rbegin(); entry != entries.rend() && !entry->IsNull(); ++entry) {
        if (entry->GetElementName() == elementName) return &entry->Element();
    }
    return nullptr;
}

void FormattingElementList::Append(StackItem item) {
    ensureNoahsArkCondition(item);
    entries.push_back(std::move(item));
}

void FormattingElementList::ClearToLastMarker() {
    while (!entries.empty()) {
        const bool isMarker = entries.back().IsNull();
        entries.pop_back();
        if (isMarker) return;
    }
}

void FormattingElementList::Remove(const Dom::Element& element) {
    if (const StackItem* entry = Find(element)) entries.erase(entries.begin() + (entry - entries.data()));
}

FormattingElementList::Bookmark FormattingElementList::BookmarkFor(const Dom::Element& element) {
    return {static_cast<std::size_t>(Find(element) - entries.data()), false};
}

void FormattingElementList::MoveBookmarkAfter(Bookmark& bookmark, const StackItem& entry) const {
    bookmark = {static_cast<std::size_t>(&entry - entries.data()), true};
}


void FormattingElementList::SwapTo(const Dom::Element& oldElement, StackItem newItem, const Bookmark& bookmark) {
    if (!bookmark.hasBeenMoved) {
        entries[bookmark.index] = std::move(newItem);
        return;
    }
    entries.insert(entries.begin() + bookmark.index + 1, std::move(newItem));
    Remove(oldElement);
}

void FormattingElementList::ensureNoahsArkCondition(const StackItem& newItem) {
    std::size_t matchCount = 0;
    for (std::size_t index = entries.size(); index-- && !entries[index].IsNull();) {
        const StackItem& candidate = entries[index];
        if (!HaveMatchingNames(newItem, candidate) || candidate.Attributes().size() != newItem.Attributes().size()) continue;
        if (!HasEveryAttributeOf(candidate, newItem)) continue;
        if (++matchCount >= NoahsArkCapacity) entries.erase(entries.begin() + index);
    }
}

}
