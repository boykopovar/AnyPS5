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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2010, 2011, 2015 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/ContainerNodeAlgorithms.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/TreeScopeOrderedMap.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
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
 * Copyright (C) 2012, 2013 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLTemplateElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/TextNodeTraversal.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentMetadata.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomLiveRange.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/GuardVirtualTable.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormControls.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"
#include "prx/libSceNKWebKit/src/HtmlMediaState.hpp"
#include "prx/libSceNKWebKit/src/MixedContent.hpp"
#include "prx/libSceNKWebKit/src/UserGestureIndicatorAbi.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <iterator>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

class DeletionQueue;

struct NodeClass {
    NodeType type;
    void (*destroy)(Node&, DeletionQueue&);
};

struct DocumentStorage : HTMLDocument {
    ParserEnvironment environment;
    UnsupportedState unsupportedState;
    FormIdObservers formIdObservers;
};

constexpr ElementName ElementsWithoutClass[] = {
    ElementName::HTML_applet, ElementName::HTML_attachment, ElementName::HTML_bgsound, ElementName::HTML_command, ElementName::HTML_datalist,
    ElementName::HTML_image, ElementName::HTML_keygen, ElementName::HTML_menuitem, ElementName::HTML_model,
};

constexpr char NodeClassName[] = "WebCore::Node";

std::int32_t APS5_VABI NodeTypeOf(const Node* self) {
    return static_cast<std::int32_t>(TypeOf(*self));
}

constexpr std::size_t GuardedVirtualFunctionCount = 512;
constexpr std::size_t NodeTypeSlot = offsetof(NodeVtable, nodeType) / sizeof(void*);

struct VirtualFunctions {
    std::array<VirtualFunction, NodeTypeSlot> beforeNodeType{MissingVirtualFunctions<NodeClassName, 0>(std::make_index_sequence<NodeTypeSlot>())};
    std::int32_t (APS5_VABI* nodeType)(const Node*){NodeTypeOf};
    std::array<VirtualFunction, GuardedVirtualFunctionCount - NodeTypeSlot - 1> afterNodeType{
        MissingVirtualFunctions<NodeClassName, NodeTypeSlot + 1>(std::make_index_sequence<GuardedVirtualFunctionCount - NodeTypeSlot - 1>())};
};

struct VirtualTable {
    const NodeClass* nodeClass;
    VirtualFunctions functions;
};

static_assert(offsetof(VirtualTable, functions) == sizeof(void*));
static_assert(offsetof(VirtualFunctions, nodeType) == offsetof(NodeVtable, nodeType));

template <const NodeClass& nodeClass>
void* VirtualTableFor() {
    static constinit VirtualTable table{&nodeClass, {}};
    return &table.functions;
}

void DestroyElement(Node& node, DeletionQueue& queue);
void DestroyTemplateElement(Node& node, DeletionQueue& queue);
void DestroyAttributeNode(Node& node, DeletionQueue& queue);
void DestroyCharacterData(Node& node, DeletionQueue& queue);
void DestroyDocument(Node& node, DeletionQueue& queue);
void DestroyDocumentType(Node& node, DeletionQueue& queue);
void DestroyDocumentFragment(Node& node, DeletionQueue& queue);

constexpr NodeClass ElementClass{NodeType::Element, DestroyElement};
constexpr NodeClass TemplateElementClass{NodeType::Element, DestroyTemplateElement};
constexpr NodeClass AttributeClass{NodeType::Attribute, DestroyAttributeNode};
constexpr NodeClass TextClass{NodeType::Text, DestroyCharacterData};
constexpr NodeClass CommentClass{NodeType::Comment, DestroyCharacterData};
constexpr NodeClass DocumentClass{NodeType::Document, DestroyDocument};
constexpr NodeClass DocumentTypeClass{NodeType::DocumentType, DestroyDocumentType};
constexpr NodeClass DocumentFragmentClass{NodeType::DocumentFragment, DestroyDocumentFragment};
constexpr NodeClass TemplateContentClass{NodeType::DocumentFragment, DestroyDocumentFragment};

const NodeClass* ClassOf(const Node& node) {
    if (!node.vtable) return nullptr;
    for (void* table : {VirtualTableFor<ElementClass>(), VirtualTableFor<TextClass>(), VirtualTableFor<CommentClass>(),
             VirtualTableFor<TemplateElementClass>(), VirtualTableFor<DocumentClass>(), VirtualTableFor<DocumentTypeClass>(),
             VirtualTableFor<DocumentFragmentClass>(), VirtualTableFor<TemplateContentClass>(), VirtualTableFor<AttributeClass>()}) {
        if (node.vtable == table) return static_cast<const NodeClass* const*>(table)[-1];
    }
    return nullptr;
}

const NodeClass& DestructibleClassOf(const Node& node) {
    const NodeClass* nodeClass = ClassOf(node);
    const Element* element = As<Element>(&node);
    const bool hasUnknownRareData = !element && node.rareDataWithBitfields & CompactPointerMask;
    const bool hasStyle = TypeOf(node) == NodeType::Attribute && static_cast<const Attr&>(node).style;
    if (!nodeClass || node.wrapper || node.rendererWithStyleFlags & CompactPointerMask || hasUnknownRareData || hasStyle)
        NotImplemented_nid_no_patch("WebCore::Node::~Node");
    if (HasFlag(node, NodeFlagHasEventTargetData)) NotImplemented_nid_no_patch("WebCore::EventTarget::~EventTarget");
    if (element) RequireDestructibleRareData(*element);
    return *nodeClass;
}

class DeletionQueue {
public:
    void Add(Node& node) {
        node.next = std::exchange(first, &node);
    }

    void DestroyAll() {
        while (first) {
            Node& node = *first;
            first = std::exchange(node.next, nullptr);
            DestructibleClassOf(node).destroy(node, *this);
        }
    }

private:
    Node* first{nullptr};
};

void ReleaseLater(Node& node, DeletionQueue& queue) {
    if (node.refCountAndParentBit == NodeRefCountIncrement) queue.Add(node);
    else node.refCountAndParentBit -= NodeRefCountIncrement;
}

void RevokeWeakPointers(Node& node) {
    if (!node.weakPtrFactory) return;
    node.weakPtrFactory->ptr = nullptr;
    ReleaseWeakImpl(node.weakPtrFactory);
}

template <typename TNode>
TNode* AllocateNode(Document* document, void* vtable, std::uint32_t flags) {
    static_assert(std::is_trivially_destructible_v<TNode>);
    auto* node = new (_ZN3WTF10fastMallocEm(sizeof(TNode))) TNode{};
    node->vtable = vtable;
    node->refCountAndParentBit = NodeRefCountIncrement;
    node->nodeFlags = flags | NodeFlagIsParsingChildrenFinished;
    if (document) {
        node->treeScope = &document->scope;
        ++RequireDocument(*document).referencingNodeCount;
    }
    return node;
}

Element* AllocateElement(Document& document, ElementName name, std::uint32_t flags) {
    switch (name) {
    case ElementName::HTML_template_:
        return AllocateNode<HTMLTemplateElement>(&document, VirtualTableFor<TemplateElementClass>(), flags);
    case ElementName::HTML_input:
        return AllocateNode<HTMLInputElement>(&document, VirtualTableFor<ElementClass>(), flags);
    case ElementName::HTML_audio:
        return AllocateNode<HTMLMediaElement>(&document, VirtualTableFor<ElementClass>(), flags);
    case ElementName::HTML_video:
        return AllocateNode<HTMLVideoElement>(&document, VirtualTableFor<ElementClass>(), flags);
    default:
        return AllocateNode<Element>(&document, VirtualTableFor<ElementClass>(), flags);
    }
}

StringImpl* LeakRef(String string) {
    return std::exchange(string.impl, nullptr);
}

void FreeDocument(Document& document);

void DropDocumentReference(Document& document) {
    if (!--RequireDocument(document).referencingNodeCount && !document.refCountAndParentBit) FreeDocument(document);
}

void FreeNode(Node& node) {
    Document& document = DocumentOf(node);
    RevokeWeakPointers(node);
    node.~Node();
    _ZN3WTF8fastFreeEPv(&node);
    DropDocumentReference(document);
}

void SetParent(Node& node, ContainerNode* parent) {
    node.parentNode = parent;
    if (parent) node.refCountAndParentBit |= NodeHasParentBit;
    else node.refCountAndParentBit &= ~NodeHasParentBit;
}

struct OrderedMapEntry {
    Element* element;
    unsigned count;
};

using OrderedMap = std::unordered_map<const StringImpl*, OrderedMapEntry>;

OrderedMap& EnsureMap(void*& slot) {
    if (!slot) slot = new OrderedMap;
    return *static_cast<OrderedMap*>(slot);
}

void AddToMap(void*& slot, const StringImpl& key, Element& element) {
    const auto [position, isNew] = EnsureMap(slot).try_emplace(&key, OrderedMapEntry{&element, 1});
    if (isNew) return;
    position->second.element = nullptr;
    ++position->second.count;
}

void RemoveFromMap(void*& slot, const StringImpl& key, Element& element) {
    if (!slot) return;
    OrderedMap& map = *static_cast<OrderedMap*>(slot);
    const auto position = map.find(&key);
    if (position == map.end()) std::terminate();
    OrderedMapEntry& entry = position->second;
    if (entry.count == 1) {
        if (entry.element && entry.element != &element) std::terminate();
        map.erase(position);
        return;
    }
    if (entry.element == &element) entry.element = nullptr;
    --entry.count;
}

Element* FindInMap(void* slot, const StringImpl& key, const TreeScope& scope, StringImpl* (&keyOf)(const Element&)) {
    if (!slot) return nullptr;
    OrderedMap& map = *static_cast<OrderedMap*>(slot);
    const auto position = map.find(&key);
    if (position == map.end()) return nullptr;
    if (position->second.element) return position->second.element;
    for (const Node* node = scope.rootNode; node; node = NextInTree(*node, scope.rootNode)) {
        const Element* element = As<Element>(node);
        if (!element || keyOf(*element) != &key) continue;
        position->second.element = const_cast<Element*>(element);
        return position->second.element;
    }
    return nullptr;
}

void DestroyMaps(TreeScope& scope) {
    delete static_cast<OrderedMap*>(std::exchange(scope.elementsById, nullptr));
    delete static_cast<OrderedMap*>(std::exchange(scope.elementsByName, nullptr));
}

void AddId(TreeScope& scope, const StringImpl& id, Element& element) {
    AddToMap(scope.elementsById, id, element);
    FormIdChanged(*scope.documentScope, id);
}

void RemoveId(TreeScope& scope, const StringImpl& id, Element& element) {
    if (!scope.elementsById) return;
    RemoveFromMap(scope.elementsById, id, element);
    FormIdChanged(*scope.documentScope, id);
}

void SetTreeScopeRecursively(Node& root, TreeScope& newScope) {
    TreeScope& oldScope = *root.treeScope;
    if (&oldScope == &newScope) return;
    Document& oldDocument = *oldScope.documentScope;
    Document& newDocument = *newScope.documentScope;
    for (const Node* node = &root; node && &oldDocument != &newDocument; node = NextInTree(*node, &root)) {
        if (TemplateContentIfExists(*node)) NotImplemented_nid_no_patch("WebCore::HTMLTemplateElement::didMoveToNewDocument");
        if (HasFlag(*node, NodeFlagHasSyntheticAttrChildNodes)) NotImplemented_nid_no_patch("WebCore::Element::didMoveToNewDocument");
    }
    ++RequireDocument(oldDocument).referencingNodeCount;
    for (const Node* current = &root; current; current = NextInTree(*current, &root)) {
        Node& node = *const_cast<Node*>(current);
        node.treeScope = &newScope;
        if (&oldDocument == &newDocument) continue;
        ++RequireDocument(newDocument).referencingNodeCount;
        --oldDocument.referencingNodeCount;
    }
    if (&oldDocument != &newDocument && !root.parentNode) MoveRangesOfDetachedTree(oldDocument, newDocument, root);
    DropDocumentReference(oldDocument);
}

struct TreeChange {
    bool isConnected;
    bool isTreeScopeChanged;
};

void InsertedIntoAncestor(Node& node, TreeChange change, ContainerNode& parentOfInsertedTree) {
    if (change.isConnected) node.nodeFlags |= NodeFlagIsConnected;
    if (HasFlag(parentOfInsertedTree, NodeFlagIsInShadowTree)) node.nodeFlags |= NodeFlagIsInShadowTree;
    Element* element = As<Element>(&node);
    if (!element || !IsInTreeScope(parentOfInsertedTree) || !change.isTreeScopeChanged) return;
    TreeScope& scope = *parentOfInsertedTree.treeScope;
    if (const StringImpl* id = IdAttributeOf(*element); id && id->length) AddId(scope, *id, *element);
    if (const StringImpl* name = NameAttributeOf(*element); name && name->length) AddToMap(scope.elementsByName, *name, *element);
    if (change.isConnected) MetadataElementInserted(*element);
}

void RemovedFromAncestor(Node& node, TreeChange change, ContainerNode& oldParentOfRemovedTree) {
    Element* element = As<Element>(&node);
    if (element && IsInTreeScope(oldParentOfRemovedTree) && change.isTreeScopeChanged) {
        TreeScope& scope = *oldParentOfRemovedTree.treeScope;
        if (const StringImpl* id = IdAttributeOf(*element); id && id->length) RemoveId(scope, *id, *element);
        if (const StringImpl* name = NameAttributeOf(*element); name && name->length) RemoveFromMap(scope.elementsByName, *name, *element);
    }
    if (change.isConnected) node.nodeFlags &= ~NodeFlagIsConnected;
    if (HasFlag(node, NodeFlagIsInShadowTree) && !HasFlag(*node.treeScope->rootNode, NodeFlagIsShadowRoot)) node.nodeFlags &= ~NodeFlagIsInShadowTree;
    if (element && change.isConnected) MetadataElementRemoved(*element, DocumentOf(oldParentOfRemovedTree));
}

void NotifyChildInserted(ContainerNode& parent, Node& child) {
    const TreeChange change{HasFlag(parent, NodeFlagIsConnected), IsInTreeScope(parent)};
    for (const Node* node = &child; node; node = NextInTree(*node, &child)) {
        InsertedIntoAncestor(*const_cast<Node*>(node), change, parent);
        auto* element = const_cast<Element*>(As<Element>(node));
        if (element && IsFormAssociated(*element)) FormControlInserted(*element);
        if (element) KeepMediaState(*element);
    }
}

void NotifyChildRemoved(ContainerNode& oldParent, Node& child) {
    const TreeChange change{HasFlag(child, NodeFlagIsConnected), IsInTreeScope(oldParent)};
    for (const Node* node = &child; node; node = NextInTree(*node, &child)) {
        auto* element = const_cast<Element*>(As<Element>(node));
        if (element && HasElementName(*element, ElementName::HTML_form)) FormRemoved(*element);
        RemovedFromAncestor(*const_cast<Node*>(node), change, oldParent);
        if (element && IsFormAssociated(*element)) FormControlRemoved(*element);
    }
}

void SetDocumentElement(Document& document, Element* element) {
    if (element == document.documentElement) return;
    if (element) Retain(*element);
    if (Element* oldElement = std::exchange(document.documentElement, element)) Release(*oldElement);
}

void ChildrenChanged(ContainerNode& parent) {
    if (Document* document = As<Document>(&parent)) SetDocumentElement(*document, FirstElementChild(*document));
}

void ChildChanged(ContainerNode& parent, const Node& child) {
    if (As<Element>(&child)) ChildrenChanged(parent);
}

void RemoveBetween(ContainerNode& parent, Node* previousChild, Node* nextChild, Node& oldChild) {
    if (nextChild) {
        nextChild->previous = previousChild;
        oldChild.next = nullptr;
    } else {
        parent.lastChild = previousChild;
    }
    if (previousChild) {
        previousChild->next = nextChild;
        oldChild.previous = nullptr;
    } else {
        parent.firstChild = nextChild;
    }
    SetParent(oldChild, nullptr);
    SetTreeScopeRecursively(oldChild, DocumentOf(parent).scope);
}

void RemoveDetachedChildren(ContainerNode& container, DeletionQueue& queue) {
    while (Node* child = container.firstChild) {
        Retain(*child);
        container.firstChild = std::exchange(child->next, nullptr);
        if (container.firstChild) container.firstChild->previous = nullptr;
        SetParent(*child, nullptr);
        SetTreeScopeRecursively(*child, DocumentOf(container).scope);
        if (IsInTreeScope(*child)) NotifyChildRemoved(container, *child);
        ReleaseLater(*child, queue);
    }
    container.lastChild = nullptr;
}

void DestroyElementData(ElementData* data) {
    if (!data || --data->refCount) return;
    if (data->inlineStyle || data->classNames) NotImplemented_nid_no_patch("WebCore::ElementData::destroy");
    WtfAbi::Release(data->idForStyleResolution);
    Attribute* attributes = nullptr;
    std::size_t count = 0;
    Attribute* outOfLineAttributes = nullptr;
    if (data->arraySizeAndFlags & ElementDataFlagIsUnique) {
        auto& unique = static_cast<UniqueElementData&>(*data);
        if (unique.presentationalHintStyle) NotImplemented_nid_no_patch("WebCore::ElementData::destroy");
        attributes = unique.attributeVector.buffer;
        count = unique.attributeVector.size;
        if (attributes != unique.attributeVector.inlineBuffer) outOfLineAttributes = attributes;
    } else {
        attributes = reinterpret_cast<Attribute*>(data + 1);
        count = data->arraySizeAndFlags >> ElementDataFlagCount;
    }
    for (Attribute& attribute : std::span(attributes, count)) {
        Name::ReleaseImpl(attribute.name);
        WtfAbi::Release(attribute.value);
    }
    if (outOfLineAttributes) _ZN3WTF8fastFreeEPv(outOfLineAttributes);
    _ZN3WTF8fastFreeEPv(data);
}

void DestroyElement(Node& node, DeletionQueue& queue) {
    auto& element = static_cast<Element&>(node);
    ForgetFormOwner(element);
    ForgetMediaState(element);
    RemoveDetachedChildren(element, queue);
    DestroyRareData(element);
    DestroyElementData(std::exchange(element.elementData, nullptr));
    Name::ReleaseImpl(std::exchange(element.tagName, nullptr));
    FreeNode(element);
}

void DestroyTemplateElement(Node& node, DeletionQueue& queue) {
    if (auto* content = std::exchange(static_cast<HTMLTemplateElement&>(node).content, nullptr)) {
        content->host = nullptr;
        queue.Add(node);
        ReleaseLater(*content, queue);
        return;
    }
    DestroyElement(node, queue);
}

void DestroyAttributeNode(Node& node, DeletionQueue&) {
    auto& attribute = static_cast<Attr&>(node);
    Name::ReleaseImpl(std::exchange(attribute.name, nullptr));
    WtfAbi::Release(std::exchange(attribute.standaloneValue, nullptr));
    FreeNode(attribute);
}

void DestroyCharacterData(Node& node, DeletionQueue&) {
    WtfAbi::Release(std::exchange(static_cast<CharacterData&>(node).data, nullptr));
    FreeNode(node);
}

void DestroyDocumentType(Node& node, DeletionQueue&) {
    auto& doctype = static_cast<DocumentType&>(node);
    WtfAbi::Release(std::exchange(doctype.name, nullptr));
    WtfAbi::Release(std::exchange(doctype.publicId, nullptr));
    WtfAbi::Release(std::exchange(doctype.systemId, nullptr));
    FreeNode(node);
}

void DestroyDocumentFragment(Node& node, DeletionQueue& queue) {
    RemoveDetachedChildren(static_cast<ContainerNode&>(node), queue);
    FreeNode(node);
}

void FreeDocument(Document& document) {
    document.refCountAndParentBit = NodeRefCountIncrement;
    DestroyDocumentMembers(document);
    RevokeWeakPointers(document);
    auto* storage = static_cast<DocumentStorage*>(&document);
    storage->~DocumentStorage();
    _ZN3WTF8fastFreeEPv(storage);
}

void DestroyDocument(Node& node, DeletionQueue& queue) {
    auto& document = static_cast<Document&>(node);
    document.refCountAndParentBit = 0;
    ++document.referencingNodeCount;
    SetDocumentElement(document, nullptr);
    DestroyMaps(document.scope);
    RemoveDetachedChildren(document, queue);
    DropDocumentReference(document);
}

ElementData* CreateElementData(std::span<const NewAttribute> attributes) {
    const std::size_t size = sizeof(ElementData) + attributes.size() * sizeof(Attribute);
    auto* data = new (_ZN3WTF10fastMallocEm(size)) ElementData{1, static_cast<std::uint32_t>(attributes.size() << ElementDataFlagCount), nullptr, nullptr, nullptr};
    auto* destination = reinterpret_cast<Attribute*>(data + 1);
    for (const NewAttribute& attribute : attributes)
        new (destination++) Attribute{Name(attribute.name).Leak(), LeakRef(attribute.value)};
    return data;
}

UniqueElementData* CreateUniqueElementData(const Element& element, std::size_t extraCount) {
    const std::span<const Attribute> existing = AttributesOf(element);
    const std::size_t capacity = std::max<std::size_t>(existing.size() + extraCount, 4);
    auto* data = new (_ZN3WTF10fastMallocEm(sizeof(UniqueElementData))) UniqueElementData{};
    data->refCount = 1;
    data->arraySizeAndFlags = ElementDataFlagIsUnique;
    AttributeVector& vector = data->attributeVector;
    vector.buffer = capacity <= 4 ? vector.inlineBuffer : static_cast<Attribute*>(_ZN3WTF10fastMallocEm(capacity * sizeof(Attribute)));
    vector.capacity = static_cast<std::uint32_t>(capacity);
    if (const ElementData* old = element.elementData) {
        if (old->inlineStyle || old->classNames) NotImplemented_nid_no_patch("WebCore::ElementData::makeUniqueCopy");
        data->arraySizeAndFlags |= old->arraySizeAndFlags & ((1u << ElementDataFlagCount) - 1);
        if (old->idForStyleResolution) {
            old->idForStyleResolution->refCount += 2;
            data->idForStyleResolution = old->idForStyleResolution;
        }
    }
    for (const Attribute& attribute : existing) {
        ++attribute.name->m_refCount;
        if (attribute.value) attribute.value->refCount += 2;
        new (&vector.buffer[vector.size++]) Attribute(attribute);
    }
    return data;
}

bool IsSvgAddress(const Attribute& attribute) {
    return IsAttributeNamed(attribute, NodeName::hrefAttr) || IsAttributeNamed(attribute, NodeName::XLink_hrefAttr);
}

void UpdateLinkState(Element& element, const Attribute& attribute) {
    const ElementName name = ElementNameOf(element);
    bool isLink = attribute.value != nullptr;
    if (name == ElementName::SVG_a) {
        if (!IsSvgAddress(attribute)) return;
        isLink = std::ranges::any_of(AttributesOf(element), [](const Attribute& other) { return other.value && IsSvgAddress(other); });
    } else if (!HasExactName(attribute, NodeName::hrefAttr) || (name != ElementName::HTML_a && name != ElementName::HTML_area)) {
        return;
    }
    element.nodeFlags = isLink ? element.nodeFlags | NodeFlagIsLink : element.nodeFlags & ~NodeFlagIsLink;
}

bool IsWheelHandler(const Element& element, const Attribute& attribute) {
    const bool isNamed = IsAttributeNamed(attribute, NodeName::onwheelAttr) || IsAttributeNamed(attribute, NodeName::onmousewheelAttr);
    return attribute.value && isNamed && (HasFlag(element, NodeFlagIsHTMLElement) || HasFlag(element, NodeFlagIsSVGElement));
}

void UpdateMaps(Element& element, const Attribute& attribute, const StringImpl* oldValue) {
    const bool isId = HasExactName(attribute, NodeName::idAttr);
    if (attribute.value == oldValue || !IsInTreeScope(element) || (!isId && !HasExactName(attribute, NodeName::nameAttr))) return;
    void*& map = isId ? element.treeScope->elementsById : element.treeScope->elementsByName;
    if (oldValue && oldValue->length) RemoveFromMap(map, *oldValue, element);
    if (attribute.value && attribute.value->length) AddToMap(map, *attribute.value, element);
}

void IdChanged(Element& element, const StringImpl* oldId, StringImpl* newId) {
    if (newId) newId->refCount += 2;
    String id(newId);
    if (InQuirksMode(DocumentOf(element))) id = WtfAbi::AtomLowercase(id);
    WtfAbi::Release(std::exchange(element.elementData->idForStyleResolution, LeakRef(std::move(id))));
    if (!IsInTreeScope(element)) return;
    if (oldId && oldId->length) FormIdChanged(DocumentOf(element), *oldId);
    if (newId && newId->length) FormIdChanged(DocumentOf(element), *newId);
}

void AttributeChanged(Element& element, const Attribute& attribute, const StringImpl* oldValue) {
    std::uint32_t& flags = element.elementData->arraySizeAndFlags;
    if (attribute.value != oldValue) {
        if (HasExactName(attribute, NodeName::classAttr)) ClassAttributeChanged(element);
        else if (HasExactName(attribute, NodeName::idAttr)) IdChanged(element, oldValue, attribute.value);
        else if (HasExactName(attribute, NodeName::nameAttr)) flags = attribute.value ? flags | ElementDataFlagHasNameAttribute : flags & ~ElementDataFlagHasNameAttribute;
    }
    UpdateLinkState(element, attribute);
    if (HasExactName(attribute, NodeName::actionAttr) && HasElementName(element, ElementName::HTML_form)) CheckFormAction(element);
    if (HasExactName(attribute, NodeName::formAttr) && IsFormAssociated(element)) FormAttributeChanged(element, oldValue);
    if (HasExactName(attribute, NodeName::typeAttr) && HasElementName(element, ElementName::HTML_input)) InputTypeChanged(element, oldValue);
    if (IsWheelHandler(element, attribute)) UnsupportedStateOf(DocumentOf(element)).hasWheelEventHandler = true;
    MetadataAttributeChanged(element, attribute);
    RaiseTreeVersion(DocumentOf(element));
}

UniqueElementData& EnsureUniqueElementData(Element& element, std::size_t extraCount) {
    if (element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagIsUnique) {
        auto& data = static_cast<UniqueElementData&>(*element.elementData);
        if (data.attributeVector.capacity - data.attributeVector.size >= extraCount) return data;
        extraCount += data.attributeVector.size / 4;
    }
    UniqueElementData* data = CreateUniqueElementData(element, extraCount);
    DestroyElementData(std::exchange(element.elementData, data));
    return *data;
}

void StoreAttribute(UniqueElementData& data, const Name& name, const String& value) {
    AttributeVector& vector = data.attributeVector;
    Attribute* const end = vector.buffer + vector.size;
    Attribute* const stored = std::find_if(vector.buffer, end, [&](const Attribute& attribute) { return attribute.name == name.Get(); });
    if (stored != end) {
        WtfAbi::Release(std::exchange(stored->value, LeakRef(value)));
        if (value.impl) return;
        Name::ReleaseImpl(stored->name);
        std::copy(stored + 1, end, stored);
        --vector.size;
    } else if (value.impl) {
        new (end) Attribute{Name(name).Leak(), LeakRef(value)};
        ++vector.size;
    }
}

template <typename TUnit>
void CopyUnits(TUnit* destination, const WtfAbi::StringView& view) {
    if (view.is8Bit) std::copy_n(static_cast<const unsigned char*>(view.data), view.length, destination);
    else std::copy_n(static_cast<const char16_t*>(view.data), view.length, destination);
}

void AppendCharacters(const Node& node, std::u16string& content) {
    const auto view = WtfAbi::ViewOf(static_cast<const CharacterData&>(node).data);
    for (unsigned index = 0; index < view.length; ++index) content += WtfAbi::CodeUnitAt(view, index);
}

Element* FirstElementNamed(const ContainerNode& parent, ElementName first, ElementName second) {
    for (Element* child = FirstElementChild(parent); child; child = NextElementSibling(*child)) {
        if (HasElementName(*child, first) || HasElementName(*child, second)) return child;
    }
    return nullptr;
}

Element* HtmlElementOf(const Document& document) {
    Element* element = DocumentElementOf(document);
    return element && HasElementName(*element, ElementName::HTML_html) ? element : nullptr;
}

}

void Retain(Node& node) {
    node.refCountAndParentBit += NodeRefCountIncrement;
}

void Release(Node& node) {
    if (node.refCountAndParentBit == NodeRefCountIncrement) RemovedLastRef(node);
    else node.refCountAndParentBit -= NodeRefCountIncrement;
}

void RequireDestructible(const Node& node) {
    DestructibleClassOf(node);
}

void RemovedLastRef(Node& node) {
    DeletionQueue queue;
    queue.Add(node);
    queue.DestroyAll();
}

NodeType TypeOf(const Node& node) {
    const NodeClass* nodeClass = ClassOf(node);
    return nodeClass ? nodeClass->type : NodeType::Unknown;
}

Document& RequireDocument(Document& document) {
    if (TypeOf(document) != NodeType::Document) NotImplemented_nid_no_patch("WebCore::Document");
    return document;
}

const Document& RequireDocument(const Document& document) {
    return RequireDocument(const_cast<Document&>(document));
}

const ParserEnvironment& ParserEnvironmentOf(const Document& document) {
    return static_cast<const DocumentStorage&>(RequireDocument(document)).environment;
}

const LoadedPage* LoadedPageOf(const Document& document) {
    const std::optional<LoadedPage>& page = ParserEnvironmentOf(document).page;
    return page ? &*page : nullptr;
}

void LeavePage(Document& document) {
    LoadedPage& page = *static_cast<DocumentStorage&>(RequireDocument(document)).environment.page;
    page.mimeType = String();
    page.lastModified.clear();
}

UnsupportedState& UnsupportedStateOf(Document& document) {
    return static_cast<DocumentStorage&>(RequireDocument(document)).unsupportedState;
}

const UnsupportedState& UnsupportedStateOf(const Document& document) {
    return UnsupportedStateOf(const_cast<Document&>(document));
}

FormIdObservers& FormIdObserversOf(Document& document) {
    return static_cast<DocumentStorage&>(RequireDocument(document)).formIdObservers;
}

bool IsHtmlDocument(const Document& document) {
    return (RequireDocument(document).documentClasses & DocumentClassHTML) != 0;
}

WeakNode CreateWeakPointer(Node& node) {
    const WeakNode pointer = EnsureWeakImpl(node.weakPtrFactory, &node);
    std::atomic_ref(pointer->refCount).fetch_add(1, std::memory_order_relaxed);
    return pointer;
}

Document& DocumentOf(const Node& node) {
    return *node.treeScope->documentScope;
}

const Node* NextInTree(const Node& node, const Node* stayWithin) {
    const Node* child = FirstChild(node);
    return child ? child : NextSkippingChildren(node, stayWithin);
}

const Node* NextSkippingChildren(const Node& node, const Node* stayWithin) {
    for (const Node* current = &node; current && current != stayWithin; current = current->parentNode) {
        if (current->next) return current->next;
    }
    return nullptr;
}

Element* ParentElement(const Node& node) {
    return As<Element>(static_cast<Node*>(node.parentNode));
}

Element* FirstElementChild(const ContainerNode& node) {
    for (Node* child = node.firstChild; child; child = child->next) {
        if (Element* element = As<Element>(child)) return element;
    }
    return nullptr;
}

Element* NextElementSibling(const Node& node) {
    for (Node* sibling = node.next; sibling; sibling = sibling->next) {
        if (Element* element = As<Element>(sibling)) return element;
    }
    return nullptr;
}

ElementName ElementNameOf(const Element& element) {
    return Markup::FindElementName(*element.tagName);
}

Namespace NamespaceOf(const Element& element) {
    return Markup::FindNamespace(element.tagName->m_namespace);
}

bool HasElementName(const Node& node, ElementName elementName) {
    const Element* element = As<Element>(&node);
    return element && Markup::NamesMatch(*element->tagName, *Markup::NameForNode(elementName).Get());
}

std::span<const Attribute> AttributesOf(const Element& element) {
    const ElementData* data = element.elementData;
    if (!data) return {};
    if (data->arraySizeAndFlags & ElementDataFlagIsUnique) {
        const auto& unique = static_cast<const UniqueElementData&>(*data);
        return {unique.attributeVector.buffer, unique.attributeVector.size};
    }
    return {reinterpret_cast<const Attribute*>(data + 1), data->arraySizeAndFlags >> ElementDataFlagCount};
}

const Attribute* FindAttribute(const Element& element, const WebCore::QualifiedNameImpl& name) {
    for (const Attribute& attribute : AttributesOf(element)) {
        if (Markup::NamesMatch(*attribute.name, name)) return &attribute;
    }
    return nullptr;
}

bool IgnoresAttributeCase(const Element& element) {
    return HasFlag(element, NodeFlagIsHTMLElement) && IsHtmlDocument(DocumentOf(element));
}

const Attribute* FindAttribute(const Element& element, const String& qualifiedName) {
    if (!qualifiedName.impl) return nullptr;
    const String name = IgnoresAttributeCase(element) ? WtfAbi::AtomLowercase(qualifiedName) : qualifiedName;
    for (const Attribute& attribute : AttributesOf(element)) {
        const StringImpl* prefix = attribute.name->m_prefix;
        const StringImpl* localName = attribute.name->m_localName;
        if (!prefix) {
            if (WtfAbi::EqualStrings(localName, name.impl)) return &attribute;
            continue;
        }
        if (name.impl->length != prefix->length + 1 + localName->length) continue;
        const auto wanted = WtfAbi::ViewOf(name.impl);
        const auto prefixView = WtfAbi::ViewOf(prefix);
        const auto localView = WtfAbi::ViewOf(localName);
        bool isEqual = WtfAbi::CodeUnitAt(wanted, prefixView.length) == u':';
        for (unsigned index = 0; isEqual && index < prefixView.length; ++index)
            isEqual = WtfAbi::CodeUnitAt(wanted, index) == WtfAbi::CodeUnitAt(prefixView, index);
        for (unsigned index = 0; isEqual && index < localView.length; ++index)
            isEqual = WtfAbi::CodeUnitAt(wanted, prefixView.length + 1 + index) == WtfAbi::CodeUnitAt(localView, index);
        if (isEqual) return &attribute;
    }
    return nullptr;
}

bool IsAttributeNamed(const Attribute& attribute, NodeName attributeName) {
    return Markup::NamesMatch(*attribute.name, *Markup::NameForNode(attributeName).Get());
}

StringImpl* AttributeValue(const Element& element, NodeName attributeName) {
    for (const Attribute& attribute : AttributesOf(element)) {
        if (IsAttributeNamed(attribute, attributeName)) return attribute.value;
    }
    return nullptr;
}

bool HasExactName(const Attribute& attribute, NodeName attributeName) {
    return attribute.name == Markup::NameForNode(attributeName).Get();
}

StringImpl* IdAttributeOf(const Element& element) {
    return element.elementData && element.elementData->idForStyleResolution ? AttributeValue(element, NodeName::idAttr) : nullptr;
}

StringImpl* NameAttributeOf(const Element& element) {
    return element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagHasNameAttribute ? AttributeValue(element, NodeName::nameAttr) : nullptr;
}

bool HaveEquivalentAttributes(const Element& left, const Element& right) {
    const std::span<const Attribute> attributes = AttributesOf(left);
    if (attributes.size() != AttributesOf(right).size()) return false;
    return std::all_of(attributes.begin(), attributes.end(), [&](const Attribute& attribute) {
        const Attribute* other = FindAttribute(right, *attribute.name);
        return other && WtfAbi::EqualStrings(attribute.value, other->value);
    });
}

Ref<Document> CreateDocument(bool isHtmlDocument, const ParserEnvironment& environment, const WtfAbi::URL& url) {
    auto* document = new (_ZN3WTF10fastMallocEm(sizeof(DocumentStorage))) DocumentStorage{};
    document->vtable = VirtualTableFor<DocumentClass>();
    document->refCountAndParentBit = NodeRefCountIncrement;
    document->nodeFlags = NodeFlagIsParsingChildrenFinished | NodeFlagIsContainerNode | NodeFlagIsDocumentNode | NodeFlagIsConnected;
    document->treeScope = &document->scope;
    document->scope.rootNode = document;
    document->scope.documentScope = document;
    document->environment = environment;
    if (environment.settings) document->settings = WebCoreAbi::ShareSettings(*environment.settings).release();
    InitializeDocument(*document, url, isHtmlDocument ? DocumentClassHTML : 0);
    return Ref<Document>::Adopt(document);
}

bool IsCustomElementNameCharacter(char32_t character) {
    constexpr char32_t Ranges[][2] = {
        {'-', '.'}, {'0', '9'}, {'_', '_'}, {'a', 'z'}, {0xb7, 0xb7}, {0xc0, 0xd6}, {0xd8, 0xf6}, {0xf8, 0x37d}, {0x37f, 0x1fff},
        {0x200c, 0x200d}, {0x203f, 0x2040}, {0x2070, 0x218f}, {0x2c00, 0x2fef}, {0x3001, 0xd7ff}, {0xf900, 0xfdcf}, {0xfdf0, 0xfffd}, {0x10000, 0xeffff}
    };
    return std::any_of(std::begin(Ranges), std::end(Ranges), [&](const char32_t (&range)[2]) { return character >= range[0] && character <= range[1]; });
}

bool IsValidCustomElementName(const StringImpl* localName) {
    constexpr std::string_view ReservedNames[] = {
        "font-face", "font-face-format", "font-face-name", "font-face-src", "font-face-uri", "missing-glyph", "annotation-xml", "color-profile"
    };
    const auto view = WtfAbi::ViewOf(localName);
    if (!view.length || WtfAbi::CodeUnitAt(view, 0) < u'a' || WtfAbi::CodeUnitAt(view, 0) > u'z') return false;
    bool hasHyphen = false;
    for (unsigned index = 0; index < view.length; ++index) {
        char32_t character = WtfAbi::CodeUnitAt(view, index);
        if (character >= 0xd800 && character <= 0xdbff && index + 1 < view.length) {
            const char16_t trail = WtfAbi::CodeUnitAt(view, index + 1);
            if (trail >= 0xdc00 && trail <= 0xdfff) {
                character = 0x10000 + ((character - 0xd800) << 10) + (trail - 0xdc00);
                ++index;
            }
        }
        if (!IsCustomElementNameCharacter(character)) return false;
        if (character == '-') hasHyphen = true;
    }
    return hasHyphen && std::none_of(std::begin(ReservedNames), std::end(ReservedNames), [&](std::string_view name) { return WtfAbi::EqualsLiteral(localName, name); });
}

Ref<Element> CreateElement(Document& document, const Name& name) {
    std::uint32_t flags = NodeFlagIsContainerNode | NodeFlagIsElementNode;
    const ElementName elementName = Markup::FindElementName(*name.Get());
    const bool isUnknown = elementName == ElementName::Unknown;
    bool isUpgradeCandidate = false;
    switch (Markup::FindNamespace(name.NamespaceURI())) {
    case Namespace::HTML: {
        flags |= NodeFlagIsHTMLElement;
        const bool isFallback = std::ranges::find(ElementsWithoutClass, elementName) != std::end(ElementsWithoutClass);
        isUpgradeCandidate = isUnknown && IsValidCustomElementName(name.LocalName());
        if ((isUnknown && !isUpgradeCandidate) || isFallback) flags |= NodeFlagIsUnknownElement;
        break;
    }
    case Namespace::SVG:
        flags |= NodeFlagIsSVGElement | NodeFlagHasCustomStyleResolveCallbacks;
        if (isUnknown) flags |= NodeFlagIsUnknownElement;
        document.sawElementsInKnownNamespaces = true;
        break;
    default:
        break;
    }
    Element* element = AllocateElement(document, elementName, flags);
    element->tagName = Name(name).Leak();
    if (isUpgradeCandidate) element->rareDataWithBitfields = RareDataCustomElementUndefined;
    return Ref<Element>::Adopt(element);
}

Ref<Attr> CreateAttributeNode(Element& element, const Name& name) {
    auto* node = AllocateNode<Attr>(&DocumentOf(element), VirtualTableFor<AttributeClass>(), 0);
    node->treeScope = element.treeScope;
    node->element = &element;
    node->name = Name(name).Leak();
    return Ref<Attr>::Adopt(node);
}

Ref<Attr> CreateAttributeNode(Document& document, const Name& name, const String& value) {
    auto* node = AllocateNode<Attr>(&document, VirtualTableFor<AttributeClass>(), 0);
    node->name = Name(name).Leak();
    node->standaloneValue = LeakRef(value);
    return Ref<Attr>::Adopt(node);
}

void AttachToElement(Attr& node, Element& element) {
    node.element = &element;
    WtfAbi::Release(std::exchange(node.standaloneValue, nullptr));
    SetTreeScopeRecursively(node, *element.treeScope);
}

void DetachFromElement(Attr& node, const String& value) {
    node.element = nullptr;
    node.standaloneValue = LeakRef(value);
    SetTreeScopeRecursively(node, DocumentOf(node).scope);
}

Ref<CharacterData> CreateTextNode(Document& document, const String& data) {
    auto* node = AllocateNode<CharacterData>(&document, VirtualTableFor<TextClass>(), NodeFlagIsCharacterData | NodeFlagIsText);
    node->data = LeakRef(data.impl ? data : String(WtfAbi::EmptyStringImpl()));
    return Ref<CharacterData>::Adopt(node);
}

Ref<CharacterData> CreateComment(Document& document, const String& data) {
    auto* node = AllocateNode<CharacterData>(&document, VirtualTableFor<CommentClass>(), NodeFlagIsCharacterData);
    node->data = LeakRef(data.impl ? data : String(WtfAbi::EmptyStringImpl()));
    return Ref<CharacterData>::Adopt(node);
}

Ref<DocumentType> CreateDocumentType(Document& document, const String& name, const String& publicId, const String& systemId) {
    auto* node = AllocateNode<DocumentType>(&document, VirtualTableFor<DocumentTypeClass>(), 0);
    node->name = LeakRef(name);
    node->publicId = LeakRef(publicId);
    node->systemId = LeakRef(systemId);
    return Ref<DocumentType>::Adopt(node);
}

Ref<ContainerNode> CreateDocumentFragment(Document& document) {
    return Ref<ContainerNode>::Adopt(AllocateNode<ContainerNode>(&document, VirtualTableFor<DocumentFragmentClass>(), NodeFlagIsContainerNode | NodeFlagIsDocumentFragment));
}

ContainerNode& TemplateContent(HTMLTemplateElement& element) {
    if (element.content) return *element.content;
    Document& contentDocument = EnsureTemplateDocument(RequireDocument(DocumentOf(element)));
    auto* content = AllocateNode<TemplateContentDocumentFragment>(&contentDocument, VirtualTableFor<TemplateContentClass>(), NodeFlagIsContainerNode | NodeFlagIsDocumentFragment);
    content->host = &element;
    element.content = content;
    return *content;
}

const ContainerNode* TemplateContentIfExists(const Node& node) {
    return HasElementName(node, ElementName::HTML_template_) ? static_cast<const HTMLTemplateElement&>(node).content : nullptr;
}

void SetCompatibilityMode(Document& document, CompatibilityMode mode) {
    if (!RequireDocument(document).compatibilityModeLocked) document.compatibilityMode = mode;
}

bool InQuirksMode(const Document& document) {
    return RequireDocument(document).compatibilityMode == CompatibilityMode::Quirks;
}

void ParserSetAttributes(Element& element, std::span<const NewAttribute> attributes) {
    if (attributes.empty()) return;
    element.elementData = CreateElementData(attributes);
    for (const Attribute& attribute : AttributesOf(element)) AttributeChanged(element, attribute, nullptr);
}

void MergeAttributes(Element& element, std::span<const NewAttribute> attributes) {
    for (const NewAttribute& attribute : attributes) {
        if (!FindAttribute(element, *attribute.name.Get())) ChangeAttribute(element, attribute.name, attribute.value);
    }
}

void ChangeAttribute(Element& element, Name name, String value) {
    const std::span<const Attribute> attributes = AttributesOf(element);
    const auto current = std::ranges::find(attributes, name.Get(), &Attribute::name);
    const bool isNew = current == attributes.end();
    if (isNew && !value.impl) return;
    const String oldValue = ValueOf(isNew ? nullptr : &*current).string;
    const Attribute changed{name.Get(), value.impl};
    UniqueElementData* data = !isNew && value.impl == oldValue.impl ? nullptr : &EnsureUniqueElementData(element, isNew ? 1 : 0);
    if (!value.impl) {
        if (Attr* node = FindAttributeNode(element, *name.Get())) DetachAttributeNode(element, *node, oldValue);
    }
    UpdateMaps(element, changed, oldValue.impl);
    if (data) StoreAttribute(*data, name, value);
    AttributeChanged(element, changed, oldValue.impl);
}

void WithAttributes(Element& element, std::span<const NewAttribute> changes, const std::function<void()>& check) {
    struct Trial {
        Element& element;
        ElementData* current;
        ~Trial() { DestroyElementData(std::exchange(element.elementData, current)); }
    };
    UniqueElementData* data = CreateUniqueElementData(element, changes.size());
    const Trial trial{element, std::exchange(element.elementData, data)};
    for (const NewAttribute& change : changes) StoreAttribute(*data, change.name, change.value);
    check();
}

void ParserAppendChild(ContainerNode& parent, Node& child) {
    if (&DocumentOf(parent) != &DocumentOf(child)) SetTreeScopeRecursively(child, DocumentOf(parent).scope);
    SetParent(child, &parent);
    if (parent.lastChild) {
        child.previous = parent.lastChild;
        parent.lastChild->next = &child;
    } else {
        parent.firstChild = &child;
    }
    parent.lastChild = &child;
    SetTreeScopeRecursively(child, *parent.treeScope);
    NotifyChildInserted(parent, child);
    ChildChanged(parent, child);
}

void ParserInsertBefore(ContainerNode& parent, Node& child, Node& nextChild) {
    if (nextChild.previous == &child || &nextChild == &child) return;
    if (&DocumentOf(parent) != &DocumentOf(child)) SetTreeScopeRecursively(child, DocumentOf(parent).scope);
    Node* previous = nextChild.previous;
    nextChild.previous = &child;
    if (previous) previous->next = &child;
    else parent.firstChild = &child;
    SetParent(child, &parent);
    child.previous = previous;
    child.next = &nextChild;
    NotifyChildInserted(parent, child);
    ChildChanged(parent, child);
}

void ParserRemoveChild(ContainerNode& parent, Node& child) {
    const Ref<Node> protectedChild(&child);
    UpdateRangesBeforeRemoving(DocumentOf(parent), child);
    RemoveBetween(parent, child.previous, child.next, child);
    NotifyChildRemoved(parent, child);
    ChildChanged(parent, child);
}

void ParserAppendData(CharacterData& node, const String& data) {
    if (!data.impl || !data.impl->length) return;
    const auto oldView = WtfAbi::ViewOf(node.data);
    const auto newView = WtfAbi::ViewOf(data.impl);
    const bool is8Bit = oldView.is8Bit && newView.is8Bit;
    void* characters = nullptr;
    StringImpl* joined = WtfAbi::CreateUninitialized(oldView.length + newView.length, is8Bit, characters);
    if (is8Bit) {
        CopyUnits(static_cast<unsigned char*>(characters), oldView);
        CopyUnits(static_cast<unsigned char*>(characters) + oldView.length, newView);
    } else {
        CopyUnits(static_cast<char16_t*>(characters), oldView);
        CopyUnits(static_cast<char16_t*>(characters) + oldView.length, newView);
    }
    WtfAbi::Release(std::exchange(node.data, joined));
}

void TakeAllChildrenFrom(ContainerNode& newParent, ContainerNode& oldParent) {
    std::vector<Ref<Node>> children;
    for (Node* child = oldParent.firstChild; child; child = child->next) children.emplace_back(child);
    UpdateRangesBeforeRemovingChildren(DocumentOf(oldParent), oldParent);
    while (Node* child = oldParent.firstChild) {
        const Ref<Node> protectedChild(child);
        RemoveBetween(oldParent, nullptr, child->next, *child);
        NotifyChildRemoved(oldParent, *child);
    }
    ChildrenChanged(oldParent);
    for (const Ref<Node>& child : children) ParserAppendChild(newParent, *child);
}

void BeginParsingChildren(Element& element) {
    element.nodeFlags &= ~NodeFlagIsParsingChildrenFinished;
}

void FinishParsingChildren(Element& element) {
    element.nodeFlags |= NodeFlagIsParsingChildrenFinished;
}

DocumentType* DoctypeOf(const Document& document) {
    for (Node* node = document.firstChild; node; node = node->next) {
        if (TypeOf(*node) == NodeType::DocumentType) return static_cast<DocumentType*>(node);
    }
    return nullptr;
}

Element* DocumentElementOf(const Document& document) {
    return RequireDocument(document).documentElement;
}

Element* HeadOf(const Document& document) {
    const Element* element = DocumentElementOf(document);
    return element ? FirstElementNamed(*element, ElementName::HTML_head, ElementName::HTML_head) : nullptr;
}

Element* BodyOf(const Document& document) {
    const Element* element = HtmlElementOf(document);
    return element ? FirstElementNamed(*element, ElementName::HTML_body, ElementName::HTML_body) : nullptr;
}

Element* BodyOrFramesetOf(const Document& document) {
    const Element* element = HtmlElementOf(document);
    return element ? FirstElementNamed(*element, ElementName::HTML_body, ElementName::HTML_frameset) : nullptr;
}

Element* ElementById(const TreeScope& scope, const StringImpl& id) {
    return FindInMap(scope.elementsById, id, scope, IdAttributeOf);
}

Element* ElementByName(const TreeScope& scope, const StringImpl& name) {
    return FindInMap(scope.elementsByName, name, scope, NameAttributeOf);
}

String TextContent(const Node& node, bool convertBreaksToNewlines) {
    std::u16string content;
    switch (TypeOf(node)) {
    case NodeType::Text:
    case NodeType::Comment:
        AppendCharacters(node, content);
        return WtfAbi::MakeString(content);
    case NodeType::Attribute: {
        const String& value = ValueOf(static_cast<const Attr&>(node)).string;
        return value.impl ? value : String(WtfAbi::EmptyStringImpl());
    }
    case NodeType::Element:
    case NodeType::DocumentFragment:
        break;
    case NodeType::Document:
    case NodeType::DocumentType:
        return String();
    case NodeType::Unknown:
        NotImplemented_nid_no_patch("WebCore::Node::nodeType");
    }
    for (const Node* current = &node; current;) {
        if (convertBreaksToNewlines && HasElementName(*current, ElementName::HTML_br)) {
            content += u'\n';
            current = NextSkippingChildren(*current, &node);
            continue;
        }
        if (IsText(*current)) AppendCharacters(*current, content);
        current = NextInTree(*current, &node);
    }
    return WtfAbi::MakeString(content);
}

String ChildTextContent(const ContainerNode& parent) {
    std::u16string text;
    for (const Node* child = parent.firstChild; child; child = child->next) {
        if (IsText(*child)) AppendCharacters(*child, text);
    }
    return WtfAbi::MakeString(text);
}

std::u16string UnitsOf(const StringImpl* string) {
    const auto view = WtfAbi::ViewOf(string);
    std::u16string units(view.length, u'\0');
    for (unsigned index = 0; index < view.length; ++index) units[index] = WtfAbi::CodeUnitAt(view, index);
    return units;
}

}
