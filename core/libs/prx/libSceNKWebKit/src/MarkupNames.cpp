/*
 * Copyright (C) 2005-2007, 2009, 2013-2014 Apple Inc. All rights reserved.
 * Copyright (C) 2009, Julien Chaffraix <jchaffraix@webkit.org>
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2011 Ericsson AB. All rights reserved.
 *
 * Derived from Source/WebCore/dom/make_names.pl@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2005-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/QualifiedName.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/MarkupNames.hpp"

#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace NKWebKit::Markup {

namespace {

using WtfAbi::String;
using WtfAbi::StringImpl;

struct NodeNameEntry {
    Namespace nodeNamespace;
    std::string_view identifier;
};

#define NKWEBKIT_HTML_ENTRY(name) {Namespace::HTML, #name},
#define NKWEBKIT_MATHML_ENTRY(name) {Namespace::MathML, #name},
#define NKWEBKIT_SVG_ENTRY(name) {Namespace::SVG, #name},
#define NKWEBKIT_ATTRIBUTE_ENTRY(name) {Namespace::None, #name},
#define NKWEBKIT_NAMESPACED_ATTRIBUTE_ENTRY(space, name) {Namespace::space, #name},
#define NKWEBKIT_COUNT(name) +1

constexpr NodeNameEntry NodeNames[] = {
    {Namespace::Unknown, ""},
    NKWEBKIT_HTML_ELEMENTS(NKWEBKIT_HTML_ENTRY)
    NKWEBKIT_MATHML_ELEMENTS(NKWEBKIT_MATHML_ENTRY)
    NKWEBKIT_SVG_ELEMENTS(NKWEBKIT_SVG_ENTRY)
    NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_HTML_ENTRY)
    NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_SVG_ENTRY)
    NKWEBKIT_ATTRIBUTES(NKWEBKIT_ATTRIBUTE_ENTRY, NKWEBKIT_NAMESPACED_ATTRIBUTE_ENTRY)
};

constexpr std::size_t HtmlCount = 0 NKWEBKIT_HTML_ELEMENTS(NKWEBKIT_COUNT);
constexpr std::size_t MathMLCount = 0 NKWEBKIT_MATHML_ELEMENTS(NKWEBKIT_COUNT);
constexpr std::size_t SvgCount = 0 NKWEBKIT_SVG_ELEMENTS(NKWEBKIT_COUNT);
constexpr std::size_t SharedCount = 0 NKWEBKIT_SHARED_ELEMENTS(NKWEBKIT_COUNT);

#undef NKWEBKIT_HTML_ENTRY
#undef NKWEBKIT_MATHML_ENTRY
#undef NKWEBKIT_SVG_ENTRY
#undef NKWEBKIT_ATTRIBUTE_ENTRY
#undef NKWEBKIT_NAMESPACED_ATTRIBUTE_ENTRY
#undef NKWEBKIT_COUNT

constexpr std::size_t FirstMathML = 1 + HtmlCount;
constexpr std::size_t FirstSvg = FirstMathML + MathMLCount;
constexpr std::size_t FirstShared = FirstSvg + SvgCount;
constexpr std::size_t FirstSharedSvgElement = FirstShared + SharedCount;
constexpr std::size_t ElementCount = FirstSharedSvgElement + SharedCount;

static_assert(static_cast<std::size_t>(TagName::FirstCaseUnadjusted) == FirstShared + SharedCount);
static_assert(static_cast<std::size_t>(NodeName::SVG_title) + 1 == ElementCount);

std::string LocalNameOf(std::string_view identifier) {
    if (identifier.ends_with('_')) identifier.remove_suffix(1);
    std::string name(identifier);
    std::replace(name.begin(), name.end(), '_', '-');
    return name;
}

std::string Lowercase(std::string name) {
    for (char& character : name) {
        if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
    }
    return name;
}

std::u16string Widen(std::string_view text) {
    return {text.begin(), text.end()};
}

constexpr std::array<std::string_view, 8> NamespaceUris = [] {
    std::array<std::string_view, 8> uris;
    uris[static_cast<std::size_t>(Namespace::HTML)] = "http://www.w3.org/1999/xhtml";
    uris[static_cast<std::size_t>(Namespace::MathML)] = "http://www.w3.org/1998/Math/MathML";
    uris[static_cast<std::size_t>(Namespace::SVG)] = "http://www.w3.org/2000/svg";
    uris[static_cast<std::size_t>(Namespace::XLink)] = "http://www.w3.org/1999/xlink";
    uris[static_cast<std::size_t>(Namespace::XML)] = "http://www.w3.org/XML/1998/namespace";
    uris[static_cast<std::size_t>(Namespace::XMLNS)] = "http://www.w3.org/2000/xmlns/";
    return uris;
}();

struct LookupTables {
    std::vector<TagName> adjustedSvgTagNames;
    std::unordered_map<std::u16string, TagName> tagsByName;

    LookupTables() {
        for (std::size_t index = 1; index < FirstSharedSvgElement; ++index) {
            const auto tagName = static_cast<TagName>(index);
            const std::string localName = LocalNameOf(NodeNames[index].identifier);
            const std::string lowercaseName = Lowercase(localName);
            if (lowercaseName == localName) {
                tagsByName.emplace(Widen(localName), tagName);
                continue;
            }
            const auto unadjusted = static_cast<std::size_t>(TagName::FirstCaseUnadjusted) + adjustedSvgTagNames.size();
            tagsByName.emplace(Widen(lowercaseName), static_cast<TagName>(unadjusted));
            adjustedSvgTagNames.push_back(tagName);
        }
    }
};

const LookupTables& GetLookupTables() {
    static const LookupTables* const tables = new LookupTables;
    return *tables;
}

struct HaveNameTablesEndedTag;
using HaveNameTablesEnded = HostThreadSlot<bool, HaveNameTablesEndedTag>;

struct NameTables {
    std::vector<String> tagNames;
    std::unordered_map<const StringImpl*, TagName> tagsByAtom;
    std::array<String, 8> namespaceURIs;
    std::vector<Name> names;

    NameTables() {
        tagNames.emplace_back();
        for (std::size_t index = 1; index < FirstSharedSvgElement; ++index) {
            tagNames.push_back(WtfAbi::AtomFrom(LocalNameOf(NodeNames[index].identifier)));
            tagsByAtom.emplace(tagNames.back().impl, static_cast<TagName>(index));
        }
        for (const TagName tagName : GetLookupTables().adjustedSvgTagNames)
            tagNames.push_back(WtfAbi::AtomLowercase(String(tagNames[static_cast<std::size_t>(tagName)])));
        for (std::size_t index = 0; index < NamespaceUris.size(); ++index) {
            if (!NamespaceUris[index].empty()) namespaceURIs[index] = WtfAbi::AtomFrom(NamespaceUris[index]);
        }
        names.resize(std::size(NodeNames));
    }

    ~NameTables() {
        HaveNameTablesEnded::Set(true);
    }
};

struct LateNameTablesTag;
using LateNameTables = HostThreadSlot<NameTables*, LateNameTablesTag>;

NameTables& GetNameTables() {
    if (!HaveNameTablesEnded::Get()) return HostThreadLocal<NameTables, NameTables>();
    if (!LateNameTables::Get()) LateNameTables::Set(new NameTables);
    return *LateNameTables::Get();
}

bool AreSameAtoms(const StringImpl* left, const StringImpl* right) {
    return left == right || (HaveNameTablesEnded::Get() && WtfAbi::EqualStrings(left, right));
}

TagName FindTagByText(const StringImpl* localName) {
    const auto& names = GetNameTables().tagNames;
    for (std::size_t index = 1; index < FirstSharedSvgElement; ++index) {
        if (WtfAbi::EqualStrings(names[index].impl, localName)) return static_cast<TagName>(index);
    }
    return TagName::Unknown;
}

}

bool NamesMatch(const WebCore::QualifiedNameImpl& left, const WebCore::QualifiedNameImpl& right) {
    return &left == &right || (AreSameAtoms(left.m_localName, right.m_localName) && AreSameAtoms(left.m_namespace, right.m_namespace));
}

TagName FindTagName(std::u16string_view lowercaseName) {
    const auto& tags = GetLookupTables().tagsByName;
    const auto found = tags.find(std::u16string(lowercaseName));
    return found == tags.end() ? TagName::Unknown : found->second;
}

TagName AdjustSvgTagName(TagName tagName) {
    if (tagName < TagName::FirstCaseUnadjusted) return tagName;
    return GetLookupTables().adjustedSvgTagNames.at(static_cast<std::size_t>(tagName) - static_cast<std::size_t>(TagName::FirstCaseUnadjusted));
}

const String& TagNameString(TagName tagName) {
    return GetNameTables().tagNames.at(static_cast<std::size_t>(tagName));
}

ElementName ElementNameForTag(Namespace nodeNamespace, TagName tagName) {
    const auto index = static_cast<std::size_t>(tagName);
    if (!index || tagName >= TagName::FirstCaseUnadjusted) return ElementName::Unknown;
    if (index >= FirstShared) {
        if (nodeNamespace == Namespace::HTML) return static_cast<ElementName>(index);
        if (nodeNamespace == Namespace::SVG) return static_cast<ElementName>(index + SharedCount);
        return ElementName::Unknown;
    }
    return NodeNames[index].nodeNamespace == nodeNamespace ? static_cast<ElementName>(index) : ElementName::Unknown;
}

TagName TagNameForElement(ElementName elementName) {
    const auto index = static_cast<std::size_t>(elementName);
    if (index >= ElementCount) return TagName::Unknown;
    return static_cast<TagName>(index >= FirstSharedSvgElement ? index - SharedCount : index);
}

Namespace FindNamespace(const StringImpl* namespaceURI) {
    if (!namespaceURI) return Namespace::None;
    const auto& uris = GetNameTables().namespaceURIs;
    for (std::size_t index = static_cast<std::size_t>(Namespace::HTML); index < uris.size(); ++index) {
        if (AreSameAtoms(uris[index].impl, namespaceURI)) return static_cast<Namespace>(index);
    }
    return Namespace::Unknown;
}

ElementName FindElementName(const WebCore::QualifiedNameImpl& name) {
    const auto& tags = GetNameTables().tagsByAtom;
    const auto found = tags.find(name.m_localName);
    if (found == tags.end() && !HaveNameTablesEnded::Get()) return ElementName::Unknown;
    return ElementNameForTag(FindNamespace(name.m_namespace), found == tags.end() ? FindTagByText(name.m_localName) : found->second);
}

const String& NamespaceURI(Namespace nodeNamespace) {
    return GetNameTables().namespaceURIs[static_cast<std::size_t>(nodeNamespace)];
}

const Name& NameForNode(NodeName nodeName) {
    const auto index = static_cast<std::size_t>(nodeName);
    if (!index || index >= std::size(NodeNames)) throw std::out_of_range("markup node name");
    Name& name = GetNameTables().names[index];
    if (!name) name = Name(String(), WtfAbi::AtomFrom(LocalNameOf(NodeNames[index].identifier)), NamespaceURI(NodeNames[index].nodeNamespace));
    return name;
}

}
