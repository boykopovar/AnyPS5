/*
 * Copyright (C) 2010 Google, Inc. All Rights Reserved.
 * Copyright (C) 2011 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLElementStack.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/HtmlElementStack.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace NKWebKit::Html {

namespace {

bool IsRoot(const StackItem& item) {
    return item.GetElementName() == ElementName::HTML_html;
}

bool IsScopeMarker(const StackItem& item) {
    switch (item.GetElementName()) {
    case ElementName::HTML_applet:
    case ElementName::HTML_caption:
    case ElementName::HTML_marquee:
    case ElementName::HTML_object:
    case ElementName::HTML_table:
    case ElementName::HTML_td:
    case ElementName::HTML_th:
    case ElementName::HTML_template_:
    case ElementName::MathML_mi:
    case ElementName::MathML_mo:
    case ElementName::MathML_mn:
    case ElementName::MathML_ms:
    case ElementName::MathML_mtext:
    case ElementName::MathML_annotation_xml:
    case ElementName::SVG_foreignObject:
    case ElementName::SVG_desc:
    case ElementName::SVG_title:
        return true;
    default:
        return IsRoot(item);
    }
}

bool IsListItemScopeMarker(const StackItem& item) {
    return IsScopeMarker(item) || item.GetElementName() == ElementName::HTML_ol || item.GetElementName() == ElementName::HTML_ul;
}

bool IsTableScopeMarker(const StackItem& item) {
    return item.GetElementName() == ElementName::HTML_table || item.GetElementName() == ElementName::HTML_template_ || IsRoot(item);
}

bool IsTableBodyScopeMarker(const StackItem& item) {
    switch (item.GetElementName()) {
    case ElementName::HTML_tbody:
    case ElementName::HTML_tfoot:
    case ElementName::HTML_thead:
    case ElementName::HTML_template_:
        return true;
    default:
        return IsRoot(item);
    }
}

bool IsTableRowScopeMarker(const StackItem& item) {
    return item.GetElementName() == ElementName::HTML_tr || item.GetElementName() == ElementName::HTML_template_ || IsRoot(item);
}

bool IsForeignContentScopeMarker(const StackItem& item) {
    return item.IsMathMlTextIntegrationPoint() || item.IsHtmlIntegrationPoint() || item.IsInHtmlNamespace();
}

bool IsButtonScopeMarker(const StackItem& item) {
    return IsScopeMarker(item) || item.GetElementName() == ElementName::HTML_button;
}

bool IsSelectScopeMarker(const StackItem& item) {
    return item.GetElementName() != ElementName::HTML_optgroup && item.GetElementName() != ElementName::HTML_option;
}

template <typename TIsTarget, typename TIsMarker>
bool IsInScopeCommon(const std::list<StackItem>& items, TIsTarget isTarget, TIsMarker isMarker) {
    for (const StackItem& item : items) {
        if (isTarget(item)) return true;
        if (isMarker(item)) return false;
    }
    return false;
}

auto IsNamed(ElementName elementName) {
    return [elementName](const StackItem& item) { return item.GetElementName() == elementName; };
}

}

StackItem& ElementStack::Top() {
    if (items.empty()) throw std::logic_error("HTML element stack is empty");
    return items.front();
}

StackItem* ElementStack::OneBelowTop() {
    return items.size() < 2 ? nullptr : &*std::next(items.begin());
}

ElementStack::Record ElementStack::Find(const Dom::Element& element) {
    return std::find_if(items.begin(), items.end(), [&](const StackItem& item) { return &item.Element() == &element; });
}

ElementStack::Record ElementStack::Topmost(ElementName elementName) {
    return std::find_if(items.begin(), items.end(), IsNamed(elementName));
}

bool ElementStack::IsAbove(Record upper, Record lower) {
    for (Record below = std::next(upper); below != items.end(); ++below) {
        if (below == lower) return true;
    }
    return false;
}

void ElementStack::Push(StackItem item) {
    items.push_front(std::move(item));
}

void ElementStack::PushBody(StackItem item) {
    bodyElement = &item.Element();
    Push(std::move(item));
}

void ElementStack::InsertAbove(StackItem item, Record below) {
    if (below == items.begin()) {
        Push(std::move(item));
        return;
    }
    Dom::BeginParsingChildren(items.insert(below, std::move(item))->Element());
}

void ElementStack::Pop() {
    Dom::FinishParsingChildren(Top().Element());
    items.pop_front();
}

void ElementStack::PopBody() {
    bodyElement = nullptr;
    Pop();
}

void ElementStack::PopAll() {
    bodyElement = nullptr;
    while (!items.empty()) Pop();
}

void ElementStack::PopUntil(ElementName elementName) {
    while (Top().GetElementName() != elementName) Pop();
}

void ElementStack::PopUntilPopped(ElementName elementName) {
    PopUntil(elementName);
    Pop();
}

void ElementStack::PopUntil(const Dom::Element& element) {
    while (&Top().Element() != &element) Pop();
}

void ElementStack::PopUntilPopped(const Dom::Element& element) {
    PopUntil(element);
    Pop();
}

void ElementStack::PopUntilNumberedHeaderPopped() {
    while (!Top().IsNumberedHeader()) Pop();
    Pop();
}

void ElementStack::PopUntilTableScopeMarker() {
    while (!IsTableScopeMarker(Top())) Pop();
}

void ElementStack::PopUntilTableBodyScopeMarker() {
    while (!IsTableBodyScopeMarker(Top())) Pop();
}

void ElementStack::PopUntilTableRowScopeMarker() {
    while (!IsTableRowScopeMarker(Top())) Pop();
}

void ElementStack::PopUntilForeignContentScopeMarker() {
    while (!IsForeignContentScopeMarker(Top())) Pop();
}

void ElementStack::Remove(const Dom::Element& element) {
    const Record record = Find(element);
    if (record == items.end()) throw std::logic_error("element is not on the HTML element stack");
    Dom::FinishParsingChildren(record->Element());
    items.erase(record);
}

bool ElementStack::IsInScope(ElementName elementName) const {
    return IsInScopeCommon(items, IsNamed(elementName), IsScopeMarker);
}

bool ElementStack::IsInScope(const Dom::Element& element) const {
    return IsInScopeCommon(items, [&](const StackItem& item) { return &item.Element() == &element; }, IsScopeMarker);
}

bool ElementStack::IsInListItemScope(ElementName elementName) const {
    return IsInScopeCommon(items, IsNamed(elementName), IsListItemScopeMarker);
}

bool ElementStack::IsInTableScope(ElementName elementName) const {
    return IsInScopeCommon(items, IsNamed(elementName), IsTableScopeMarker);
}

bool ElementStack::IsInButtonScope(ElementName elementName) const {
    return IsInScopeCommon(items, IsNamed(elementName), IsButtonScopeMarker);
}

bool ElementStack::IsInSelectScope(ElementName elementName) const {
    return IsInScopeCommon(items, IsNamed(elementName), IsSelectScopeMarker);
}

bool ElementStack::HasNumberedHeaderInScope() const {
    return IsInScopeCommon(items, [](const StackItem& item) { return item.IsNumberedHeader(); }, IsScopeMarker);
}

bool ElementStack::HasTemplate() const {
    return IsInScopeCommon(items, IsNamed(ElementName::HTML_template_), IsRoot);
}

ElementStack::Record ElementStack::FurthestBlockFor(const Dom::Element& formattingElement) {
    Record furthestBlock = items.end();
    for (Record record = items.begin(); record != items.end(); ++record) {
        if (&record->Element() == &formattingElement) return furthestBlock;
        if (record->IsSpecial()) furthestBlock = record;
    }
    return items.end();
}

}
