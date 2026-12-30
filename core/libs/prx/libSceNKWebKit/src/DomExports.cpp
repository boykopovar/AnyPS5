/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 *
 * Derived from Source/WebCore/dom/Node.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/ContainerNode.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2003-2018 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Text.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2003-2018 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/CharacterData.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2011 Google Inc. All Rights Reserved.
 * Copyright (C) 2012, 2013 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/TreeScope.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2018 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/DocumentFragment.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008, 2009, 2011, 2012 Google Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) Research In Motion Limited 2010-2011. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Document.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/DomExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WebCoreParsersExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <cerrno>
#include <functional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

using namespace NKWebKit::WebCoreAbi;
namespace Dom = NKWebKit::Dom;
using Dom::AsAtom;
using Dom::Checked;
using Dom::NullAtom;
namespace Markup = NKWebKit::Markup;
namespace WtfAbi = NKWebKit::WtfAbi;
using NKWebKit::WtfAbi::AtomString;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::int32_t IndexSizeError = 0;

constexpr std::uint16_t PositionEquivalent = 0x00;
constexpr std::uint16_t PositionDisconnected = 0x01;
constexpr std::uint16_t PositionPreceding = 0x02;
constexpr std::uint16_t PositionFollowing = 0x04;
constexpr std::uint16_t PositionContains = 0x08;
constexpr std::uint16_t PositionContainedBy = 0x10;
constexpr std::uint16_t PositionImplementationSpecific = 0x20;

bool IsEmpty(const StringImpl* impl) {
    return !impl || !impl->length;
}

const AtomString& NullIfEmpty(const AtomString& atom) {
    return IsEmpty(atom.string.impl) ? NullAtom() : atom;
}

void SynchronizeStyleAttribute(const Element& element) {
    if (element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagStyleAttributeIsDirty)
        NotImplemented_nid_no_patch("WebCore::StyledElement::synchronizeStyleAttributeInternal");
}

void SynchronizeSvgAttributes(const Element& element) {
    if (element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagAnimatedSVGAttributesAreDirty)
        NotImplemented_nid_no_patch("WebCore::SVGElement::synchronizeAttribute");
}

void SynchronizeAttributes(const Element& element) {
    SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
}

const AtomString& ValueOf(const Attribute* attribute) {
    return attribute ? AsAtom(attribute->value) : NullAtom();
}

const Attribute* FindAttributeByName(const Element& element, const WebCore::QualifiedNameImpl& name) {
    if (&name == Markup::NameForNode(Dom::NodeName::styleAttr).Get()) SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
    return Dom::FindAttribute(element, name);
}

const Attribute* FindAttributeByName(const Element& element, const AtomString& qualifiedName) {
    const bool isStyle = Dom::IgnoresAttributeCase(element) ? WtfAbi::EqualsLettersIgnoringAsciiCase(qualifiedName.string.impl, "style") : WtfAbi::EqualsLiteral(qualifiedName.string.impl, "style");
    if (isStyle) SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
    return Dom::FindAttribute(element, qualifiedName.string);
}

const Attribute* FindAttributeByNamespace(const Element& element, const AtomString& namespaceURI, const AtomString& localName) {
    if (!element.elementData) return nullptr;
    return FindAttributeByName(element, *Markup::Name(String(), localName.string, namespaceURI.string).Get());
}

WtfAbi::StringView AttributeView(const Element* self, const WebCore::QualifiedName* attributeName, const char* function) {
    const Attribute* attribute = FindAttributeByName(Checked(self, function), Checked(Checked(attributeName, function).m_impl, function));
    return WtfAbi::ViewOf(attribute ? attribute->value : nullptr);
}

Element* ShadowHostOf(const Node& node) {
    if (Dom::HasFlag(*node.treeScope->rootNode, NodeFlagIsShadowRoot)) NotImplemented_nid_no_patch("WebCore::ShadowRoot::host");
    return nullptr;
}

const Element* DocumentElementIfDocument(const Node& node) {
    return Dom::TypeOf(node) == Dom::NodeType::Document ? Dom::DocumentElementOf(static_cast<const Document&>(node)) : nullptr;
}

const Element* NamespaceStart(const Node& node) {
    switch (Dom::TypeOf(node)) {
    case Dom::NodeType::Element:
        return static_cast<const Element*>(&node);
    case Dom::NodeType::Document:
        return DocumentElementIfDocument(node);
    case Dom::NodeType::DocumentType:
    case Dom::NodeType::DocumentFragment:
        return nullptr;
    case Dom::NodeType::Text:
    case Dom::NodeType::Comment:
        return Dom::ParentElement(node);
    case Dom::NodeType::Unknown:
        break;
    }
    NotImplemented_nid_no_patch("WebCore::Node::nodeType");
    return nullptr;
}

const AtomString& LocateDefaultNamespace(const Node& node, const AtomString& prefix) {
    for (const Element* element = NamespaceStart(node); element; element = Dom::ParentElement(*element)) {
        const WebCore::QualifiedNameImpl& tagName = *element->tagName;
        if (tagName.m_namespace && WtfAbi::EqualStrings(tagName.m_prefix, prefix.string.impl)) return AsAtom(tagName.m_namespace);
        SynchronizeAttributes(*element);
        for (const Attribute& attribute : Dom::AttributesOf(*element)) {
            const WebCore::QualifiedNameImpl& name = *attribute.name;
            if (Markup::FindNamespace(name.m_namespace) != Markup::Namespace::XMLNS) continue;
            const bool isDefault = !prefix.string.impl && !name.m_prefix && WtfAbi::EqualsLiteral(name.m_localName, "xmlns");
            const bool isPrefixed = WtfAbi::EqualsLiteral(name.m_prefix, "xmlns") && WtfAbi::EqualStrings(name.m_localName, prefix.string.impl);
            if (isDefault || isPrefixed) return IsEmpty(attribute.value) ? NullAtom() : AsAtom(attribute.value);
        }
    }
    return NullAtom();
}

const AtomString& LocateNamespacePrefix(const Node& node, const AtomString& namespaceURI) {
    for (const Element* element = NamespaceStart(node); element; element = Dom::ParentElement(*element)) {
        if (WtfAbi::EqualStrings(element->tagName->m_namespace, namespaceURI.string.impl)) return AsAtom(element->tagName->m_prefix);
        SynchronizeAttributes(*element);
        for (const Attribute& attribute : Dom::AttributesOf(*element)) {
            if (WtfAbi::EqualsLiteral(attribute.name->m_prefix, "xmlns") && WtfAbi::EqualStrings(attribute.value, namespaceURI.string.impl))
                return AsAtom(attribute.name->m_localName);
        }
    }
    return NullAtom();
}

bool HaveEqualValues(const Node& left, const Node& right) {
    switch (Dom::TypeOf(left)) {
    case Dom::NodeType::DocumentType: {
        const auto& leftType = static_cast<const DocumentType&>(left);
        const auto& rightType = static_cast<const DocumentType&>(right);
        return WtfAbi::EqualStrings(leftType.name, rightType.name) && WtfAbi::EqualStrings(leftType.publicId, rightType.publicId)
            && WtfAbi::EqualStrings(leftType.systemId, rightType.systemId);
    }
    case Dom::NodeType::Element: {
        const auto& leftElement = static_cast<const Element&>(left);
        const auto& rightElement = static_cast<const Element&>(right);
        SynchronizeAttributes(leftElement);
        SynchronizeAttributes(rightElement);
        return leftElement.tagName == rightElement.tagName && Dom::HaveEquivalentAttributes(leftElement, rightElement);
    }
    case Dom::NodeType::Text:
    case Dom::NodeType::Comment:
        return WtfAbi::EqualStrings(static_cast<const CharacterData&>(left).data, static_cast<const CharacterData&>(right).data);
    case Dom::NodeType::Document:
    case Dom::NodeType::DocumentFragment:
        return true;
    case Dom::NodeType::Unknown:
        break;
    }
    NotImplemented_nid_no_patch("WebCore::Node::nodeType");
    return false;
}

bool AreEqualNodes(const Node& leftRoot, const Node& rightRoot) {
    const Node* left = &leftRoot;
    const Node* right = &rightRoot;
    while (left && right) {
        if (Dom::TypeOf(*left) != Dom::TypeOf(*right) || !HaveEqualValues(*left, *right)) return false;
        if (!Dom::FirstChild(*left) != !Dom::FirstChild(*right)) return false;
        if (left != &leftRoot && !left->next != !right->next) return false;
        left = Dom::NextInTree(*left, &leftRoot);
        right = Dom::NextInTree(*right, &rightRoot);
    }
    return !left && !right;
}

std::uint16_t CompareDetached(const Node& first, const Node& second) {
    const std::uint16_t direction = std::greater<>{}(&first, &second) ? PositionPreceding : PositionFollowing;
    return PositionDisconnected | PositionImplementationSpecific | direction;
}

std::vector<const Node*> ChainFromRoot(const Node& node) {
    std::vector<const Node*> chain;
    for (const Node* current = &node; current; current = current->parentNode) chain.push_back(current);
    std::reverse(chain.begin(), chain.end());
    return chain;
}

std::uint16_t CompareSiblings(const Node& first, const Node& second) {
    for (const Node* node = second.previous; node; node = node->previous) {
        if (node == &first) return PositionFollowing;
    }
    return PositionPreceding;
}

void RequireKnownType(const Node& node) {
    if (Dom::TypeOf(node) == Dom::NodeType::Unknown) NotImplemented_nid_no_patch("WebCore::Node::nodeType");
}

}

extern "C" {

unsigned APS5_VABI _ZNK7WebCore4Node16computeNodeIndexEv(const Node* self) {
    unsigned count = 0;
    for (const Node* sibling = Checked(self, __func__).previous; sibling; sibling = sibling->previous) ++count;
    return count;
}

bool APS5_VABI _ZNK7WebCore4Node14isDescendantOfERKS0_(const Node* self, const Node* other) {
    const Node& node = Checked(self, __func__);
    const Node& candidate = Checked(other, __func__);
    if (Dom::HasFlag(candidate, NodeFlagIsDocumentNode))
        return node.treeScope->rootNode == &candidate && !Dom::HasFlag(node, NodeFlagIsDocumentNode) && Dom::HasFlag(node, NodeFlagIsConnected);
    if (!Dom::FirstChild(candidate) || Dom::HasFlag(node, NodeFlagIsConnected) != Dom::HasFlag(candidate, NodeFlagIsConnected)) return false;
    for (const Node* ancestor = node.parentNode; ancestor; ancestor = ancestor->parentNode) {
        if (ancestor == &candidate) return true;
    }
    return false;
}

bool APS5_VABI _ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(const Node* self, const Node* node) {
    const Node& container = Checked(self, __func__);
    if (!node) return false;
    for (const Node* current = &Checked(node, __func__); current; current = current->parentNode ? current->parentNode : ShadowHostOf(*current)) {
        if (current == &container) return true;
    }
    return false;
}

Document* APS5_VABI _ZNK7WebCore4Node13ownerDocumentEv(const Node* self) {
    const Node& node = Checked(self, __func__);
    Document& document = Dom::DocumentOf(node);
    return static_cast<const Node*>(&document) == &node ? nullptr : &document;
}

const WtfAbi::URL& APS5_VABI _ZNK7WebCore4Node7baseURIEv(const Node* self) {
    Dom::RequireWebKit613(__func__);
    const auto read = [function = __func__]<typename T>(const T* pointer) -> const T& {
        if (reinterpret_cast<std::uintptr_t>(pointer) % alignof(T)) throw std::invalid_argument(std::string(function) + ": unaligned pointer");
        return Checked(pointer, function);
    };
    const Node& node = read(self);
    const TreeScope& scope = read(node.treeScope);
    const Document& document = read(scope.documentScope);
    if (Dom::DocumentByIdentifier(document.context.identifier) != &document) NotImplemented_nid_no_patch("WebCore::Node::baseURI on an unregistered document");
    if (Dom::UnsupportedStateOf(document).isBaseUrlUnknown) NotImplemented_nid_no_patch("WebCore::ContentSecurityPolicy::allowBaseURI");
    const WtfAbi::URL& base = document.baseURL;
    return base.impl ? base : _ZN3WTF13aboutBlankURLEv();
}

Element* APS5_VABI _ZNK7WebCore4Node10shadowHostEv(const Node* self) {
    return ShadowHostOf(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore4Node11textContentEb(const Node* self, bool convertBreaksToNewlines) {
    return Dom::TextContent(Checked(self, __func__), convertBreaksToNewlines);
}

bool APS5_VABI _ZNK7WebCore4Node11isEqualNodeEPS0_(const Node* self, Node* other) {
    const Node& node = Checked(self, __func__);
    return other && AreEqualNodes(node, Checked(other, __func__));
}

bool APS5_VABI _ZNK7WebCore4Node18isDefaultNamespaceERKN3WTF10AtomStringE(const Node* self, const AtomString* potentiallyEmptyNamespace) {
    const AtomString& namespaceURI = NullIfEmpty(Checked(potentiallyEmptyNamespace, __func__));
    return WtfAbi::EqualStrings(LocateDefaultNamespace(Checked(self, __func__), NullAtom()).string.impl, namespaceURI.string.impl);
}

const AtomString* APS5_VABI _ZNK7WebCore4Node18lookupNamespaceURIERKN3WTF10AtomStringE(const Node* self, const AtomString* potentiallyEmptyPrefix) {
    return &LocateDefaultNamespace(Checked(self, __func__), NullIfEmpty(Checked(potentiallyEmptyPrefix, __func__)));
}

const AtomString* APS5_VABI _ZNK7WebCore4Node12lookupPrefixERKN3WTF10AtomStringE(const Node* self, const AtomString* namespaceURI) {
    const AtomString& wanted = Checked(namespaceURI, __func__);
    return IsEmpty(wanted.string.impl) ? &NullAtom() : &LocateNamespacePrefix(Checked(self, __func__), wanted);
}

std::uint16_t APS5_VABI _ZN7WebCore4Node23compareDocumentPositionERS0_(Node* self, Node* otherNode) {
    const Node& first = Checked(self, __func__);
    const Node& second = Checked(otherNode, __func__);
    if (&first == &second) return PositionEquivalent;
    RequireKnownType(first);
    RequireKnownType(second);
    if (Dom::HasFlag(first, NodeFlagIsConnected) != Dom::HasFlag(second, NodeFlagIsConnected) || first.treeScope != second.treeScope)
        return CompareDetached(first, second);
    const std::vector<const Node*> firstChain = ChainFromRoot(first);
    const std::vector<const Node*> secondChain = ChainFromRoot(second);
    if (firstChain.front() != secondChain.front()) return CompareDetached(first, second);
    const auto [firstBranch, secondBranch] = std::mismatch(firstChain.begin(), firstChain.end(), secondChain.begin(), secondChain.end());
    if (firstBranch == firstChain.end()) return PositionFollowing | PositionContainedBy;
    if (secondBranch == secondChain.end()) return PositionPreceding | PositionContains;
    return CompareSiblings(**firstBranch, **secondBranch);
}

void APS5_VABI _ZN7WebCore4Node14removedLastRefEv(Node* self) {
    Dom::RemovedLastRef(Checked(self, __func__));
}

unsigned APS5_VABI _ZNK7WebCore13ContainerNode15countChildNodesEv(const ContainerNode* self) {
    unsigned count = 0;
    for (const Node* child = Checked(self, __func__).firstChild; child; child = child->next) ++count;
    return count;
}

String APS5_VABI _ZNK7WebCore4Text9wholeTextEv(const CharacterData* self) {
    const Node* start = &Checked(self, __func__);
    while (start->previous && Dom::IsText(*start->previous)) start = start->previous;
    std::u16string content;
    for (const Node* node = start; node && Dom::IsText(*node); node = node->next) {
        const auto view = WtfAbi::ViewOf(static_cast<const CharacterData*>(node)->data);
        for (unsigned index = 0; index < view.length; ++index) content += WtfAbi::CodeUnitAt(view, index);
    }
    return WtfAbi::MakeString(content);
}

ExceptionOrString APS5_VABI _ZN7WebCore13CharacterData13substringDataEjj(CharacterData* self, unsigned offset, unsigned count) {
    StringImpl& data = *Checked(self, __func__).data;
    if (offset > data.length) return ExceptionOrString(DomException{IndexSizeError, nullptr});
    data.refCount += 2;
    return ExceptionOrString(WtfAbi::SubstringSharingImpl(String(&data), offset, count));
}

const AtomString* APS5_VABI _ZNK7WebCore7Element12getAttributeERKNS_13QualifiedNameE(const Element* self, const WebCore::QualifiedName* name) {
    return &ValueOf(FindAttributeByName(Checked(self, __func__), Checked(Checked(name, __func__).m_impl, __func__)));
}

const AtomString* APS5_VABI _ZNK7WebCore7Element12getAttributeERKN3WTF10AtomStringE(const Element* self, const AtomString* qualifiedName) {
    return &ValueOf(FindAttributeByName(Checked(self, __func__), Checked(qualifiedName, __func__)));
}

const AtomString* APS5_VABI _ZNK7WebCore7Element14getAttributeNSERKN3WTF10AtomStringES4_(const Element* self, const AtomString* namespaceURI, const AtomString* localName) {
    return &ValueOf(FindAttributeByNamespace(Checked(self, __func__), Checked(namespaceURI, __func__), Checked(localName, __func__)));
}

bool APS5_VABI _ZNK7WebCore7Element12hasAttributeERKNS_13QualifiedNameE(const Element* self, const WebCore::QualifiedName* name) {
    return FindAttributeByName(Checked(self, __func__), Checked(Checked(name, __func__).m_impl, __func__)) != nullptr;
}

bool APS5_VABI _ZNK7WebCore7Element12hasAttributeERKN3WTF10AtomStringE(const Element* self, const AtomString* qualifiedName) {
    return FindAttributeByName(Checked(self, __func__), Checked(qualifiedName, __func__)) != nullptr;
}

bool APS5_VABI _ZNK7WebCore7Element14hasAttributeNSERKN3WTF10AtomStringES4_(const Element* self, const AtomString* namespaceURI, const AtomString* localName) {
    return FindAttributeByNamespace(Checked(self, __func__), Checked(namespaceURI, __func__), Checked(localName, __func__)) != nullptr;
}

bool APS5_VABI _ZNK7WebCore7Element13hasAttributesEv(const Element* self) {
    const Element& element = Checked(self, __func__);
    SynchronizeAttributes(element);
    return !Dom::AttributesOf(element).empty();
}

int APS5_VABI _ZNK7WebCore7Element20getIntegralAttributeERKNS_13QualifiedNameE(const Element* self, const WebCore::QualifiedName* attributeName) {
    const WebCore::ExpectedInt result = _ZN7WebCore16parseHTMLIntegerEN3WTF10StringViewE(AttributeView(self, attributeName, __func__));
    return result.hasValue ? result.value : 0;
}

unsigned APS5_VABI _ZNK7WebCore7Element28getUnsignedIntegralAttributeERKNS_13QualifiedNameE(const Element* self, const WebCore::QualifiedName* attributeName) {
    const auto result = _ZN7WebCore27parseHTMLNonNegativeIntegerEN3WTF10StringViewE(AttributeView(self, attributeName, __func__));
    return result.hasValue ? result.value : 0;
}

Element* APS5_VABI _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF10AtomStringE(const TreeScope* self, const AtomString* elementId) {
    return _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(self, &Checked(elementId, __func__).string);
}

Element* APS5_VABI _ZNK7WebCore9TreeScope14getElementByIdERKN3WTF6StringE(const TreeScope* self, const String* elementId) {
    const TreeScope& scope = Checked(self, __func__);
    const StringImpl* wanted = Checked(elementId, __func__).impl;
    if (IsEmpty(wanted)) return nullptr;
    const String atom = WtfAbi::LookUpAtom(WtfAbi::ViewOf(wanted));
    return atom.impl ? Dom::ElementById(scope, *atom.impl) : nullptr;
}

Element* APS5_VABI _ZNK7WebCore9TreeScope16getElementByNameERKN3WTF10AtomStringE(const TreeScope* self, const AtomString* name) {
    const TreeScope& scope = Checked(self, __func__);
    const StringImpl* wanted = Checked(name, __func__).string.impl;
    if (IsEmpty(wanted)) return nullptr;
    const String atom = WtfAbi::LookUpAtom(WtfAbi::ViewOf(wanted));
    return atom.impl ? Dom::ElementByName(scope, *atom.impl) : nullptr;
}

Node* APS5_VABI _ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(const TreeScope* self, Node* node) {
    const TreeScope& scope = Checked(self, __func__);
    if (!node) return nullptr;
    Node& start = Checked(node, __func__);
    if (start.treeScope == &scope) return &start;
    return Dom::HasFlag(start, NodeFlagIsInShadowTree) ? ShadowHostOf(start) : nullptr;
}

Element* APS5_VABI _ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(const TreeScope* self, Element* element) {
    return static_cast<Element*>(_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(self, element));
}

Element* APS5_VABI _ZNK7WebCore16DocumentFragment14getElementByIdERKN3WTF10AtomStringE(const ContainerNode* self, const AtomString* id) {
    const ContainerNode& fragment = Checked(self, __func__);
    const StringImpl* wanted = Checked(id, __func__).string.impl;
    if (IsEmpty(wanted)) return nullptr;
    if (Dom::HasFlag(fragment, NodeFlagIsShadowRoot)) NotImplemented_nid_no_patch("WebCore::ShadowRoot");
    for (const Node* node = fragment.firstChild; node; node = Dom::NextInTree(*node, &fragment)) {
        const Element* element = Dom::As<Element>(node);
        if (element && WtfAbi::EqualStrings(Dom::AttributeValue(*element, Dom::NodeName::idAttr), wanted)) return const_cast<Element*>(element);
    }
    return nullptr;
}

DocumentType* APS5_VABI _ZNK7WebCore8Document7doctypeEv(const Document* self) {
    return Dom::DoctypeOf(Checked(self, __func__));
}

Element* APS5_VABI _ZNK7WebCore8Document4bodyEv(const Document* self) {
    return Dom::BodyOf(Checked(self, __func__));
}

Element* APS5_VABI _ZN7WebCore8Document4headEv(Document* self) {
    return Dom::HeadOf(Checked(self, __func__));
}

Element* APS5_VABI _ZNK7WebCore8Document14bodyOrFramesetEv(const Document* self) {
    return Dom::BodyOrFramesetOf(Checked(self, __func__));
}

String APS5_VABI _ZNK7WebCore8Document10compatModeEv(const Document* self) {
    return WtfAbi::MakeString(Dom::InQuirksMode(Checked(self, __func__)) ? u"BackCompat" : u"CSS1Compat");
}

Dom::Ref<ContainerNode> APS5_VABI _ZN7WebCore8Document22createDocumentFragmentEv(Document* self) {
    return Dom::CreateDocumentFragment(Checked(self, __func__));
}

Dom::Ref<CharacterData> APS5_VABI _ZN7WebCore8Document14createTextNodeERKN3WTF6StringE(Document* self, const String* data) {
    return Dom::CreateTextNode(Checked(self, __func__), Checked(data, __func__));
}

Dom::Ref<CharacterData> APS5_VABI _ZN7WebCore8Document13createCommentERKN3WTF6StringE(Document* self, const String* data) {
    return Dom::CreateComment(Checked(self, __func__), Checked(data, __func__));
}

}
