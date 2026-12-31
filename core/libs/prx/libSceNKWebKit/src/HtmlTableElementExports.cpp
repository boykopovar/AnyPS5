/*
 * Copyright (C) 1997 Martin Jones (mjones@kde.org)
 *           (C) 1997 Torben Weis (weis@kde.org)
 *           (C) 1998 Waldo Bastian (bastian@kde.org)
 *           (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2003, 2004, 2005, 2006, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTableCellElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

/*
 * Copyright (C) 1997 Martin Jones (mjones@kde.org)
 *           (C) 1997 Torben Weis (weis@kde.org)
 *           (C) 1998 Waldo Bastian (bastian@kde.org)
 *           (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2003, 2004, 2005, 2006, 2008, 2010, 2011 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTableElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

/*
 * Copyright (C) 1997 Martin Jones (mjones@kde.org)
 *           (C) 1997 Torben Weis (weis@kde.org)
 *           (C) 1998 Waldo Bastian (bastian@kde.org)
 *           (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2003, 2004, 2005, 2006, 2007, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTableRowElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

/*
 * Copyright (C) 2008, 2011, 2012, 2013 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTableRowsCollection.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2010-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLParserIdioms.h@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/HtmlTableElementExports.hpp"

#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceNKWebKit/include/WebCoreParsersExports.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::HasElementName;
using Dom::Ref;
using Markup::ElementName;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::StringImpl;

constexpr std::array<std::string_view, 4> ScopeNames{"row", "col", "rowgroup", "colgroup"};

struct Scopes {
    std::array<AtomString, 4> values{AtomString{WtfAbi::AtomFrom(ScopeNames[0])}, AtomString{WtfAbi::AtomFrom(ScopeNames[1])}, AtomString{WtfAbi::AtomFrom(ScopeNames[2])}, AtomString{WtfAbi::AtomFrom(ScopeNames[3])}};
};
constexpr std::uint32_t MaximumColumnSpan = 1000;
constexpr std::uint32_t MaximumRowSpan = 65534;

const StringImpl* ValueOf(const Element& element, NodeName name) {
    const Attribute* attribute = Dom::FindAttribute(element, *Markup::NameForNode(name).Get());
    return attribute ? attribute->value : nullptr;
}

std::uint32_t SpanOf(const Element& cell, NodeName name, std::uint32_t minimum, std::uint32_t maximum) {
    const auto span = _ZN7WebCore27parseHTMLNonNegativeIntegerEN3WTF10StringViewE(WtfAbi::ViewOf(ValueOf(cell, name)));
    if (span.hasValue) return std::clamp(static_cast<std::uint32_t>(span.value), minimum, maximum);
    return span.error == WtfAbi::HTMLIntegerParsingError::PositiveOverflow ? maximum : 1;
}

bool IsCell(const Node& node) {
    return HasElementName(node, ElementName::HTML_td) || HasElementName(node, ElementName::HTML_th);
}

bool IsSection(const Node& node) {
    return HasElementName(node, ElementName::HTML_thead) || HasElementName(node, ElementName::HTML_tbody) || HasElementName(node, ElementName::HTML_tfoot);
}

Ref<Element> FirstChildNamed(const Element& table, ElementName name) {
    for (Node* child = table.firstChild; child; child = child->next) {
        if (HasElementName(*child, name)) return Ref<Element>(static_cast<Element*>(child));
    }
    return {};
}

class RowSearch {
public:
    explicit RowSearch(const Element& row) : row_(row) {}

    void CountRowsOf(const ContainerNode& parent) {
        for (const Node* child = parent.firstChild; child && !isFound_; child = child->next) Count(*child);
    }

    void CountTableRows(const Element& table) {
        CountSections(table, ElementName::HTML_thead);
        for (const Node* child = table.firstChild; child && !isFound_; child = child->next) {
            if (HasElementName(*child, ElementName::HTML_tbody)) CountRowsOf(static_cast<const Element&>(*child));
            else Count(*child);
        }
        CountSections(table, ElementName::HTML_tfoot);
    }

    int Index() const { return isFound_ ? index_ : -1; }

private:
    void Count(const Node& node) {
        isFound_ = &node == &row_;
        if (!isFound_ && HasElementName(node, ElementName::HTML_tr)) ++index_;
    }

    void CountSections(const Element& table, ElementName name) {
        for (const Node* child = table.firstChild; child && !isFound_; child = child->next) {
            if (HasElementName(*child, name)) CountRowsOf(static_cast<const Element&>(*child));
        }
    }

    const Element& row_;
    int index_{};
    bool isFound_{};
};

}

extern "C" {

const AtomString* APS5_VABI _ZNK7WebCore20HTMLTableCellElement5scopeEv(const Element* self) {
    const StringImpl* value = ValueOf(Checked(self, __func__), NodeName::scopeAttr);
    const auto found = std::ranges::find_if(ScopeNames, [&](std::string_view name) { return WtfAbi::EqualsLettersIgnoringAsciiCase(value, name); });
    return found == ScopeNames.end() ? &Dom::EmptyAtom() : &HostThreadLocal<Scopes, Scopes>().values[found - ScopeNames.begin()];
}

unsigned APS5_VABI _ZNK7WebCore20HTMLTableCellElement7colSpanEv(const Element* self) {
    return SpanOf(Checked(self, __func__), NodeName::colspanAttr, 1, MaximumColumnSpan);
}

unsigned APS5_VABI _ZNK7WebCore20HTMLTableCellElement18rowSpanForBindingsEv(const Element* self) {
    return SpanOf(Checked(self, __func__), NodeName::rowspanAttr, 0, MaximumRowSpan);
}

int APS5_VABI _ZNK7WebCore20HTMLTableCellElement9cellIndexEv(const Element* self) {
    const Element& cell = Checked(self, __func__);
    const Element* parent = Dom::ParentElement(cell);
    if (!parent || !HasElementName(*parent, ElementName::HTML_tr)) return -1;
    int index = 0;
    for (const Node* node = cell.previous; node; node = node->previous) index += IsCell(*node);
    return index;
}

Ref<Element> APS5_VABI _ZNK7WebCore16HTMLTableElement7captionEv(const Element* self) {
    return FirstChildNamed(Checked(self, __func__), ElementName::HTML_caption);
}

Ref<Element> APS5_VABI _ZNK7WebCore16HTMLTableElement5tHeadEv(const Element* self) {
    return FirstChildNamed(Checked(self, __func__), ElementName::HTML_thead);
}

Ref<Element> APS5_VABI _ZNK7WebCore16HTMLTableElement5tFootEv(const Element* self) {
    return FirstChildNamed(Checked(self, __func__), ElementName::HTML_tfoot);
}

int APS5_VABI _ZNK7WebCore19HTMLTableRowElement8rowIndexEv(const Element* self) {
    const Element& row = Checked(self, __func__);
    const Element* table = Dom::ParentElement(row);
    if (table && IsSection(*table)) table = Dom::ParentElement(*table);
    if (!table || !HasElementName(*table, ElementName::HTML_table)) return -1;
    RowSearch search(row);
    search.CountTableRows(*table);
    return search.Index();
}

int APS5_VABI _ZNK7WebCore19HTMLTableRowElement15sectionRowIndexEv(const Element* self) {
    const Element& row = Checked(self, __func__);
    const Element* parent = Dom::ParentElement(row);
    if (!parent) return -1;
    RowSearch search(row);
    if (IsSection(*parent)) search.CountRowsOf(*parent);
    else if (HasElementName(*parent, ElementName::HTML_table)) search.CountTableRows(*parent);
    return search.Index();
}

}
