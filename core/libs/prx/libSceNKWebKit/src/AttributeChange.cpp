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

#include "prx/libSceNKWebKit/src/AttributeChange.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/src/DocumentNeeds.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"
#include "prx/libSceNKWebKit/src/HtmlScript.hpp"
#include "prx/libSceNKWebKit/src/MixedContent.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

constexpr const char* ChangeFunction = "WebCore::Element::attributeChanged";

struct CharacterRange {
    char32_t first;
    char32_t last;
};

constexpr CharacterRange NameStartRanges[] = {
    {':', ':'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}, {0xc0, 0xd6}, {0xd8, 0xf6}, {0xf8, 0x2ff}, {0x370, 0x37d}, {0x37f, 0x1fff},
    {0x200c, 0x200d}, {0x2070, 0x218f}, {0x2c00, 0x2fef}, {0x3001, 0xd7ff}, {0xf900, 0xfdcf}, {0xfdf0, 0xfffd}, {0x10000, 0xeffff},
};

constexpr CharacterRange OtherNameRanges[] = {{'-', '-'}, {'.', '.'}, {'0', '9'}, {0xb7, 0xb7}, {0x300, 0x36f}, {0x203f, 0x2040}};

template <std::size_t Size>
bool IsIn(const CharacterRange (&ranges)[Size], char32_t character) {
    return std::ranges::any_of(ranges, [&](const CharacterRange& range) { return character >= range.first && character <= range.last; });
}

std::u32string CodePointsOf(std::u16string_view units) {
    std::u32string characters;
    for (std::size_t index = 0; index < units.size(); ++index) {
        const char16_t unit = units[index];
        const bool isPair = (unit & 0xfc00) == 0xd800 && index + 1 < units.size() && (units[index + 1] & 0xfc00) == 0xdc00;
        characters += isPair ? 0x10000 + ((char32_t(unit) - 0xd800) << 10) + (units[++index] - 0xdc00) : char32_t(unit);
    }
    return characters;
}

bool IsValidName(std::u16string_view name) {
    const std::u32string characters = CodePointsOf(name);
    if (characters.empty() || !IsIn(NameStartRanges, characters.front())) return false;
    return std::all_of(characters.begin() + 1, characters.end(), [](char32_t character) { return IsIn(NameStartRanges, character) || IsIn(OtherNameRanges, character); });
}

bool IsValidNamePart(std::u16string_view name) {
    return name.find(u':') == name.npos && IsValidName(name);
}

std::optional<Name> ParseQualifiedName(const String& namespaceURI, const String& qualifiedName) {
    const std::u16string units = UnitsOf(qualifiedName.impl);
    const std::u16string_view text = units;
    const std::size_t colon = text.find(u':');
    if (colon == text.npos) return IsValidNamePart(text) ? std::optional(Name(String(), qualifiedName, namespaceURI)) : std::nullopt;
    const std::u16string_view prefix = text.substr(0, colon);
    const std::u16string_view localName = text.substr(colon + 1);
    if (!IsValidNamePart(prefix) || !IsValidNamePart(localName)) return std::nullopt;
    return Name(WtfAbi::AtomFrom(prefix), WtfAbi::AtomFrom(localName), namespaceURI);
}

bool HasValidNamespace(const Name& name) {
    const Namespace nameNamespace = Markup::FindNamespace(name.NamespaceURI());
    if (name.Prefix() && nameNamespace == Namespace::None) return false;
    if (WtfAbi::EqualsLiteral(name.Prefix(), "xml") && nameNamespace != Namespace::XML) return false;
    const bool isDeclaration = WtfAbi::EqualsLiteral(name.Prefix() ? name.Prefix() : name.LocalName(), "xmlns");
    return isDeclaration == (nameNamespace == Namespace::XMLNS);
}

bool IsNamed(const Name& name, NodeName nodeName) {
    return name.Get() == Markup::NameForNode(nodeName).Get();
}

bool GivesScriptSource(const Element& element, const Name& changedName) {
    const bool isSvg = HasElementName(element, ElementName::SVG_script);
    if (!isSvg && !HasElementName(element, ElementName::HTML_script)) return false;
    const StringImpl* source = AttributeValue(element, isSvg ? NodeName::hrefAttr : NodeName::srcAttr);
    if (!source && isSvg) source = AttributeValue(element, NodeName::XLink_hrefAttr);
    if (!source || !source->length) return false;
    if (!isSvg) return IsNamed(changedName, NodeName::srcAttr);
    const Attribute changed{changedName.Get(), nullptr};
    return IsAttributeNamed(changed, NodeName::hrefAttr) || IsAttributeNamed(changed, NodeName::XLink_hrefAttr);
}

void CheckChange(const Element& element, const Name& changedName, const ParserEnvironment& environment) {
    if (GivesScriptSource(element, changedName)) Html::PrepareScript(element, environment);
    const bool isAction = IsNamed(changedName, NodeName::actionAttr) && HasElementName(element, ElementName::HTML_form);
    if (isAction && !HasSecureAction(element)) NotImplemented_nid_no_patch("WebCore::MixedContentChecker::checkFormForMixedContent");
}

void RequireSupported(Element& element, std::span<const NewAttribute> changes) {
    if (HasElementName(element, ElementName::HTML_input)) {
        for (const NewAttribute& change : changes)
            if (IsNamed(change.name, NodeName::typeAttr)) RequireKnownInputValue(element, change.value.impl);
    }
    const std::optional<ChangeRules> rules = ChangeRulesOf(DocumentOf(element), ChangeFunction);
    if (!rules) return;
    WithAttributes(element, changes, [&] {
        CheckChangedElement(element, rules->settings, ChangeFunction);
        for (const NewAttribute& change : changes) CheckChange(element, change.name, rules->environment);
    });
}

void ApplyChanges(Element& element, std::span<const NewAttribute> changes) {
    for (const NewAttribute& change : changes) ChangeAttribute(element, change.name, change.value);
}

void Change(Element& element, const NewAttribute& change) {
    RequireSupported(element, {&change, 1});
    ApplyChanges(element, {&change, 1});
}

AttributeNodeResult PlaceNode(Element& element, Attr& node, Ref<Attr> oldNode, const Attribute* replaced) {
    const Name name(node.name);
    std::vector<NewAttribute> changes;
    const Attribute* target = replaced;
    if (!replaced || !Markup::NamesMatch(*replaced->name, *name.Get())) {
        if (replaced) changes.push_back({Name(replaced->name), String()});
        target = FindAttribute(element, *name.Get());
    }
    changes.push_back({target ? Name(target->name) : name, ValueOf(node).string});
    RequireSupported(element, changes);
    if (replaced) {
        const String replacedValue = ValueOf(replaced).string;
        if (oldNode) DetachAttributeNode(element, *oldNode, replacedValue);
        else oldNode = CreateAttributeNode(DocumentOf(element), name, replacedValue);
    }
    AttachAttributeNode(element, node);
    ApplyChanges(element, changes);
    return {std::move(oldNode)};
}

bool IsUsedByAnotherElement(const Attr& node, const Element& element) {
    return node.element && node.element != &element;
}

}

void SetAttribute(Element& element, const Name& name, const String& value) {
    const Attribute* current = FindSynchronizedAttribute(element, *name.Get());
    if (current || value.impl) Change(element, {current ? Name(current->name) : name, value});
}

void SetAttribute(Element& element, NodeName name, const String& value) {
    SetAttribute(element, Markup::NameForNode(name), value);
}

std::optional<ExceptionCode> SetAttribute(Element& element, const String& qualifiedName, const String& value) {
    if (!IsValidName(UnitsOf(qualifiedName.impl))) return ExceptionCode::InvalidCharacter;
    const Attribute* current = FindSynchronizedAttribute(element, qualifiedName);
    if (current) Change(element, {Name(current->name), value});
    else if (value.impl) Change(element, {Name(String(), IgnoresAttributeCase(element) ? WtfAbi::AtomLowercase(qualifiedName) : qualifiedName, String()), value});
    return std::nullopt;
}

std::optional<ExceptionCode> SetAttribute(Element& element, const String& namespaceURI, const String& qualifiedName, const String& value) {
    const std::optional<Name> name = ParseQualifiedName(namespaceURI, qualifiedName);
    if (!name) return ExceptionCode::InvalidCharacter;
    if (!HasValidNamespace(*name)) return ExceptionCode::Namespace;
    SetAttribute(element, *name, value);
    return std::nullopt;
}

bool RemoveAttribute(Element& element, const Attribute* attribute) {
    if (!attribute) return false;
    Change(element, {Name(attribute->name), String()});
    return true;
}

void SetValue(Attr& node, const String& value) {
    if (node.element) {
        SetAttribute(*node.element, Name(node.name), value);
        return;
    }
    String standaloneValue = value;
    std::swap(node.standaloneValue, standaloneValue.impl);
}

AttributeNodeResult SetAttributeNode(Element& element, Attr& node) {
    node.name->m_localName->refCount += 2;
    const String localName(node.name->m_localName);
    Ref<Attr> oldNode(FindAttributeNode(element, IgnoresAttributeCase(element) ? WtfAbi::AtomLowercase(localName) : localName));
    if (oldNode.Get() == &node) return {std::move(oldNode)};
    if (IsUsedByAnotherElement(node, element)) return {{}, ExceptionCode::InUseAttribute};
    return PlaceNode(element, node, std::move(oldNode), FindSynchronizedAttribute(element, localName));
}

AttributeNodeResult SetNamespacedAttributeNode(Element& element, Attr& node) {
    Ref<Attr> oldNode(FindAttributeNode(element, *node.name));
    if (oldNode.Get() == &node) return {std::move(oldNode)};
    if (IsUsedByAnotherElement(node, element)) return {{}, ExceptionCode::InUseAttribute};
    return PlaceNode(element, node, std::move(oldNode), FindSynchronizedAttribute(element, *node.name));
}

AttributeNodeResult RemoveAttributeNode(Element& element, Attr& node) {
    const Attribute* attribute = node.element == &element ? FindSynchronizedAttribute(element, *node.name) : nullptr;
    if (!attribute) return {{}, ExceptionCode::NotFound};
    const NewAttribute change{Name(attribute->name), String()};
    RequireSupported(element, {&change, 1});
    Ref<Attr> removed(&node);
    DetachAttributeNode(element, node, ValueOf(attribute).string);
    ApplyChanges(element, {&change, 1});
    return {std::move(removed)};
}

AttributeNodeResult DetachAttribute(Element& element, const Attribute* attribute) {
    if (!attribute) return {{}, ExceptionCode::NotFound};
    const NewAttribute change{Name(attribute->name), String()};
    RequireSupported(element, {&change, 1});
    Ref<Attr> node(FindAttributeNode(element, *attribute->name));
    if (!node) node = CreateAttributeNode(DocumentOf(element), change.name, ValueOf(attribute).string);
    ApplyChanges(element, {&change, 1});
    return {std::move(node)};
}

}
