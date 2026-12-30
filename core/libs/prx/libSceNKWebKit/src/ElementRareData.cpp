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

#include "prx/libSceNKWebKit/src/ElementRareData.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

struct RareDataStorage : ElementRareData {
    explicit RareDataStorage(Element& element) : attributes{nullptr, &element} {
        isElementRareData = 1;
        classes.element = &element;
        classes.attributeName = reinterpret_cast<const WebCore::QualifiedName*>(&className);
    }

    std::vector<Ref<Attr>> attributeNodes{};
    std::vector<Name> refusedAttributes{};
    std::optional<bool> isSheetRefused{};
    Name className{Markup::NameForNode(NodeName::classAttr)};
    NamedNodeMap attributes;
    DOMTokenList classes{};
};

static_assert(sizeof(Name) == sizeof(WebCore::QualifiedName));

RareDataStorage* StorageOf(const Element& element) {
    return static_cast<RareDataStorage*>(reinterpret_cast<ElementRareData*>(element.rareDataWithBitfields & CompactPointerMask));
}

RareDataStorage& EnsureStorage(Element& element) {
    if (RareDataStorage* existing = StorageOf(element)) return *existing;
    auto* storage = new (_ZN3WTF10fastMallocEm(sizeof(RareDataStorage))) RareDataStorage(element);
    element.rareDataWithBitfields |= reinterpret_cast<std::uintptr_t>(static_cast<ElementRareData*>(storage));
    return *storage;
}

void DetachAttributeNode(const Element& element, Attr& node) {
    if (const Attribute* attribute = FindAttribute(element, *node.name)) {
        if (attribute->value) attribute->value->refCount += 2;
        node.standaloneValue = attribute->value;
    }
    node.element = nullptr;
}

bool MentionsMarkup(const StringImpl* text) {
    std::u16string units = UnitsOf(text);
    std::ranges::transform(units, units.begin(), [](char16_t unit) { return WtfAbi::ToASCIILower(unit); });
    return units.find(u"<script") != std::u16string::npos || units.find(u"<style") != std::u16string::npos;
}

bool MayUseNonce(const Element& element) {
    if (element.hasDuplicateAttribute) return false;
    if (!HasElementName(element, ElementName::HTML_script) && !HasElementName(element, ElementName::SVG_script)) return true;
    return std::ranges::none_of(AttributesOf(element), [](const Attribute& attribute) { return MentionsMarkup(attribute.name->m_localName) || MentionsMarkup(attribute.value); });
}

}

NamedNodeMap& EnsureAttributeMap(Element& element) {
    RareDataStorage& storage = EnsureStorage(element);
    storage.attributeMap = &storage.attributes;
    return storage.attributes;
}

DOMTokenList& EnsureClassList(Element& element) {
    RareDataStorage& storage = EnsureStorage(element);
    storage.classList = &storage.classes;
    return storage.classes;
}

void ClassAttributeChanged(Element& element) {
    if (RareDataStorage* storage = StorageOf(element)) storage->classes.tokensNeedUpdating = 1;
}

Ref<Attr> EnsureAttributeNode(Element& element, const Attribute& attribute) {
    std::vector<Ref<Attr>>& nodes = EnsureStorage(element).attributeNodes;
    const auto existing = std::ranges::find_if(nodes, [&](const Ref<Attr>& node) { return Markup::NamesMatch(*node->name, *attribute.name); });
    if (existing != nodes.end()) return *existing;
    nodes.push_back(CreateAttributeNode(element, Name(attribute.name)));
    element.nodeFlags |= NodeFlagHasSyntheticAttrChildNodes;
    return nodes.back();
}

const StringImpl* NonceOf(const Element& element) {
    const RareDataStorage* storage = StorageOf(element);
    return storage && storage->nonce.string.impl && MayUseNonce(element) ? storage->nonce.string.impl : nullptr;
}

void SetNonce(Element& element, StringImpl& nonce) {
    if (!nonce.length && !StorageOf(element)) return;
    nonce.refCount += 2;
    EnsureStorage(element).nonce = {String(&nonce)};
}

void RefuseAttribute(Element& element, const Attribute& attribute) {
    EnsureStorage(element).refusedAttributes.emplace_back(attribute.name);
}

bool IsAttributeRefused(const Element& element, const Attribute& attribute) {
    const RareDataStorage* storage = StorageOf(element);
    return storage && std::ranges::any_of(storage->refusedAttributes, [&](const Name& name) { return Markup::NamesMatch(*name.Get(), *attribute.name); });
}

void RefuseSheet(Element& element) {
    std::optional<bool>& isRefused = EnsureStorage(element).isSheetRefused;
    isRefused = isRefused.value_or(true);
}

void AcceptSheet(Element& element) {
    EnsureStorage(element).isSheetRefused = false;
}

bool IsSheetRefused(const Element& element) {
    const RareDataStorage* storage = StorageOf(element);
    return storage && storage->isSheetRefused.value_or(false);
}

void RequireDestructibleRareData(const Element& element) {
    const RareDataStorage* data = StorageOf(element);
    if (!data) return;
    const void* const others[] = {data->nodeLists, data->mutationObserverData, data->computedStyle, data->dataset, data->shadowRoot, data->customElementReactionQueue,
        data->intersectionObserverData, data->resizeObserverData, data->animationRareData.buffer, data->beforePseudoElement, data->afterPseudoElement, data->partList, data->partNames,
        data->attributes.wrapper, data->classes.isSupportedToken};
    if (std::ranges::any_of(others, [](const void* other) { return other != nullptr; })) NotImplemented_nid_no_patch("WebCore::ElementRareData::~ElementRareData");
    for (const Ref<Attr>& node : data->attributeNodes) {
        if (node->refCountAndParentBit == NodeRefCountIncrement) RequireDestructible(*node);
    }
}

void DestroyRareData(Element& element) {
    RareDataStorage* storage = StorageOf(element);
    if (!storage) return;
    for (const Ref<Attr>& node : storage->attributeNodes) DetachAttributeNode(element, *node);
    element.rareDataWithBitfields &= ~CompactPointerMask;
    storage->~RareDataStorage();
    _ZN3WTF8fastFreeEPv(storage);
}

}
