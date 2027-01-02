/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2007 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 *           (C) 2007 Eric Seidel (eric@webkit.org)
 *
 * Derived from Source/WebCore/dom/Element.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2013, 2014 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/ElementData.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2009, 2010, 2012 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Attr.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2013 Apple Inc. All rights reserved.
 *           (C) 2007 Eric Seidel (eric@webkit.org)
 *
 * Derived from Source/WebCore/dom/NamedNodeMap.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2015, 2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/DOMTokenList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/ElementAttributeExports.hpp"

#include "prx/libSceNKWebKit/include/HtmlSpaceTrimExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::FindSynchronizedAttribute;
using Dom::Ref;
using Dom::ValueOf;
using Markup::NodeName;
using WebCore::QualifiedName;
using WtfAbi::AtomString;
using WtfAbi::String;
using WtfAbi::Vector;

constexpr std::u16string_view HtmlSpaces = u" \t\n\f\r";

Ref<Attr> NodeFor(Element& element, const Attribute* attribute) {
    return attribute ? Dom::EnsureAttributeNode(element, *attribute) : Ref<Attr>();
}

Ref<Attr> FindNode(Element& element, const AtomString* qualifiedName, const char* function) {
    return NodeFor(element, FindSynchronizedAttribute(element, Checked(qualifiedName, function).string));
}

Ref<Attr> FindNode(Element& element, const AtomString* namespaceURI, const AtomString* localName, const char* function) {
    return NodeFor(element, FindSynchronizedAttribute(element, Checked(namespaceURI, function).string, Checked(localName, function).string));
}

Element& ElementOf(const NamedNodeMap* map, const char* function) {
    return Checked(Checked(map, function).element, function);
}

const AtomString& ValueOf(const DOMTokenList& list, const char* function) {
    return ValueOf(FindSynchronizedAttribute(Checked(list.element, function), Checked(Checked(list.attributeName, function).m_impl, function)));
}

Vector<AtomString>& TokensOf(DOMTokenList& list, const char* function) {
    if (!list.tokensNeedUpdating) return list.tokens;
    const std::u16string text = Dom::UnitsOf(ValueOf(list, function).string.impl);
    const std::u16string_view units = text;
    std::unordered_set<const WtfAbi::StringImpl*> addedTokens;
    Vector<AtomString> tokens;
    for (std::size_t start = units.find_first_not_of(HtmlSpaces); start != units.npos;) {
        const std::size_t end = std::min(units.find_first_of(HtmlSpaces, start), units.size());
        const AtomString token{WtfAbi::AtomFrom(units.substr(start, end - start))};
        if (addedTokens.insert(token.string.impl).second) tokens.append(token);
        start = units.find_first_not_of(HtmlSpaces, end);
    }
    list.tokens = std::move(tokens);
    list.tokensNeedUpdating = 0;
    return list.tokens;
}

const Attribute* FindLanguageAttribute(const Element& element) {
    const Attribute* language = nullptr;
    for (const Attribute& attribute : Dom::AttributesOf(element)) {
        if (!WtfAbi::EqualsLiteral(attribute.name->m_localName, "lang")) continue;
        if (Markup::FindNamespace(attribute.name->m_namespace) == Markup::Namespace::XML) return &attribute;
        if (!attribute.name->m_namespace) language = &attribute;
    }
    return language;
}

const Attribute* FindLinkAttribute(const Element& element) {
    const Attribute* link = FindSynchronizedAttribute(element, *Markup::NameForNode(NodeName::hrefAttr).Get());
    if ((link && link->value) || !Dom::HasElementName(element, Markup::ElementName::SVG_a)) return link;
    return FindSynchronizedAttribute(element, *Markup::NameForNode(NodeName::XLink_hrefAttr).Get());
}

}

extern "C" {

Ref<Attr> APS5_VABI _ZN7WebCore7Element16getAttributeNodeERKN3WTF10AtomStringE(Element* self, const AtomString* qualifiedName) {
    return FindNode(Checked(self, __func__), qualifiedName, __func__);
}

Ref<Attr> APS5_VABI _ZN7WebCore7Element18getAttributeNodeNSERKN3WTF10AtomStringES4_(Element* self, const AtomString* namespaceURI, const AtomString* localName) {
    return FindNode(Checked(self, __func__), namespaceURI, localName, __func__);
}

NamedNodeMap* APS5_VABI _ZNK7WebCore7Element10attributesEv(const Element* self) {
    return &Dom::EnsureAttributeMap(const_cast<Element&>(Checked(self, __func__)));
}

DOMTokenList* APS5_VABI _ZN7WebCore7Element9classListEv(Element* self) {
    return &Dom::EnsureClassList(Checked(self, __func__));
}

OwnedUrl APS5_VABI _ZNK7WebCore7Element15getURLAttributeERKNS_13QualifiedNameE(const Element* self, const QualifiedName* name) {
    const Element& element = Checked(self, __func__);
    const Attribute* attribute = FindSynchronizedAttribute(element, Checked(Checked(name, __func__).m_impl, __func__));
    return Dom::CompleteUrl(Dom::DocumentOf(element), ValueOf(attribute).string, false);
}

OwnedUrl APS5_VABI _ZNK7WebCore7Element15absoluteLinkURLEv(const Element* self) {
    const Element& element = Checked(self, __func__);
    const Attribute* link = Dom::HasFlag(element, NodeFlagIsLink) ? FindLinkAttribute(element) : nullptr;
    if (!link || !link->value || !link->value->length) return OwnedUrl();
    return Dom::CompleteUrl(Dom::DocumentOf(element), _ZN7WebCore33stripLeadingAndTrailingHTMLSpacesERKN3WTF6StringE(ValueOf(link).string), false);
}

AtomString APS5_VABI _ZNK7WebCore7Element24computeInheritedLanguageEv(const Element* self) {
    const Element& element = Checked(self, __func__);
    for (const Element* ancestor = &element; ancestor; ancestor = Dom::ParentElement(*ancestor)) {
        if (const Attribute* language = FindLanguageAttribute(*ancestor)) return ValueOf(language);
    }
    return AtomString{WtfAbi::AtomFrom(Dom::DocumentOf(element).contentLanguage)};
}

const AtomString* APS5_VABI _ZNK7WebCore4Attr5valueEv(const Attr* self) {
    const Attr& attribute = Checked(self, __func__);
    if (attribute.element) Dom::Readable(attribute.element, __func__);
    return &ValueOf(attribute);
}

void APS5_VABI _ZN7WebCore12NamedNodeMap3refEv(NamedNodeMap* self) {
    Dom::Retain(ElementOf(self, __func__));
}

void APS5_VABI _ZN7WebCore12NamedNodeMap5derefEv(NamedNodeMap* self) {
    Dom::Release(ElementOf(self, __func__));
}

unsigned APS5_VABI _ZNK7WebCore12NamedNodeMap6lengthEv(const NamedNodeMap* self) {
    const Element& element = ElementOf(self, __func__);
    Dom::SynchronizeAllAttributes(element);
    return static_cast<unsigned>(Dom::AttributesOf(element).size());
}

Ref<Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap4itemEj(const NamedNodeMap* self, unsigned index) {
    Element& element = ElementOf(self, __func__);
    Dom::SynchronizeAllAttributes(element);
    const auto attributes = Dom::AttributesOf(element);
    return NodeFor(element, index < attributes.size() ? &attributes[index] : nullptr);
}

Ref<Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap12getNamedItemERKN3WTF10AtomStringE(const NamedNodeMap* self, const AtomString* qualifiedName) {
    return FindNode(ElementOf(self, __func__), qualifiedName, __func__);
}

Ref<Attr> APS5_VABI _ZNK7WebCore12NamedNodeMap14getNamedItemNSERKN3WTF10AtomStringES4_(const NamedNodeMap* self, const AtomString* namespaceURI, const AtomString* localName) {
    return FindNode(ElementOf(self, __func__), namespaceURI, localName, __func__);
}

const AtomString* APS5_VABI _ZNK7WebCore12DOMTokenList5valueEv(const DOMTokenList* self) {
    return &ValueOf(Checked(self, __func__), __func__);
}

bool APS5_VABI _ZNK7WebCore12DOMTokenList8containsERKN3WTF10AtomStringE(const DOMTokenList* self, const AtomString* token) {
    const Vector<AtomString>& tokens = TokensOf(const_cast<DOMTokenList&>(Checked(self, __func__)), __func__);
    const WtfAbi::StringImpl* wanted = Checked(token, __func__).string.impl;
    return std::ranges::any_of(tokens, [&](const AtomString& candidate) { return candidate.string.impl == wanted; });
}

Vector<AtomString>* APS5_VABI _ZN7WebCore12DOMTokenList6tokensEv(DOMTokenList* self) {
    return &TokensOf(Checked(self, __func__), __func__);
}

}
