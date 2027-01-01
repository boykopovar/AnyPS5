/*
 * Copyright (C) 2020 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/BoundaryPoint.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2020 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/SimpleRange.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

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
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * (C) 2000 Gunnstein Lye (gunnstein@netcom.no)
 * (C) 2000 Frederik Holljen (frederik.holljen@hig.no)
 * (C) 2001 Peter Kelly (pmk@post.com)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2011 Motorola Mobility. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Range.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/TreeRange.hpp"

#include <algorithm>
#include <limits>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

struct Branches {
    const Node* commonAncestor{};
    const Node* first{};
    const Node* second{};
};

std::size_t DepthOf(const Node& node) {
    std::size_t depth = 0;
    for (const Node* ancestor = node.parentNode; ancestor; ancestor = ancestor->parentNode) ++depth;
    return depth;
}

const Node* ClimbFrom(const Node* node, const Node*& branch) {
    branch = node;
    return node->parentNode;
}

Branches BranchesOf(const Node& firstNode, const Node& secondNode) {
    Branches branches;
    const Node* first = &firstNode;
    const Node* second = &secondNode;
    const std::size_t firstDepth = DepthOf(firstNode);
    const std::size_t secondDepth = DepthOf(secondNode);
    for (std::size_t depth = firstDepth; depth > secondDepth; --depth) first = ClimbFrom(first, branches.first);
    for (std::size_t depth = secondDepth; depth > firstDepth; --depth) second = ClimbFrom(second, branches.second);
    while (first != second) {
        first = ClimbFrom(first, branches.first);
        second = ClimbFrom(second, branches.second);
    }
    branches.commonAncestor = first;
    return branches;
}

bool IsOffsetBeforeChild(std::uint32_t offset, const Node& child) {
    return offset <= NodeIndexOf(child);
}

const Node* FirstNodeIn(const TreePoint& start) {
    if (HasFlag(*start.container, NodeFlagIsCharacterData)) return start.container.Get();
    const Node* child = ChildAt(*start.container, start.offset);
    return child ? child : NextSkippingChildren(*start.container, nullptr);
}

const Node* NodeBehind(const TreePoint& end) {
    const Node* child = ChildAt(*end.container, end.offset);
    return child ? child : NextSkippingChildren(*end.container, nullptr);
}

const Node& RootOf(const Node& node) {
    if (IsInTreeScope(node)) return *node.treeScope->rootNode;
    const Node* root = &node;
    while (root->parentNode) root = root->parentNode;
    return *root;
}

WtfAbi::StringView PartIn(const TreeSpan& span, const Node& text) {
    WtfAbi::StringView part = WtfAbi::ViewOf(static_cast<const CharacterData&>(text).data);
    const std::uint32_t start = &text == span.start.container.Get() ? span.start.offset : 0;
    const std::uint32_t end = &text == span.end.container.Get() ? span.end.offset : std::numeric_limits<std::uint32_t>::max();
    if (start >= part.length) return {part.data, 0, part.is8Bit};
    part.data = static_cast<const unsigned char*>(part.data) + std::size_t{start} * (part.is8Bit ? sizeof(char) : sizeof(char16_t));
    part.length = std::min(part.length - start, end - start);
    return part;
}

template <typename TFunction>
void ForEachPartIn(const TreeSpan& span, TFunction function) {
    const Node* nodeBehind = NodeBehind(span.end);
    for (const Node* node = FirstNodeIn(span.start); node && node != nodeBehind; node = NextInTree(*node, nullptr)) {
        if (!IsText(*node)) continue;
        if (const WtfAbi::StringView part = PartIn(span, *node); part.length) function(part);
    }
}

template <typename TUnit>
void JoinPartsIn(const TreeSpan& span, void* characters) {
    auto* destination = static_cast<TUnit*>(characters);
    ForEachPartIn(span, [&destination](const WtfAbi::StringView& part) {
        for (unsigned index = 0; index < part.length; ++index) *destination++ = static_cast<TUnit>(WtfAbi::CodeUnitAt(part, index));
    });
}

}

std::uint32_t NodeIndexOf(const Node& node) {
    std::uint32_t index = 0;
    for (const Node* sibling = node.previous; sibling; sibling = sibling->previous) ++index;
    return index;
}

std::uint32_t ContentLengthOf(const Node& node) {
    if (const auto* text = As<CharacterData>(&node)) return WtfAbi::ViewOf(text->data).length;
    std::uint32_t count = 0;
    for (const Node* child = FirstChild(node); child; child = child->next) ++count;
    return count;
}

Node* ChildAt(const Node& node, std::uint32_t index) {
    Node* child = FirstChild(node);
    for (; child && index; --index) child = child->next;
    return child;
}

bool IsInside(const Node& node, const Node& container) {
    const Node* ancestor = &node;
    while (ancestor && ancestor != &container) ancestor = ancestor->parentNode;
    return ancestor != nullptr;
}

bool IsInSameTree(const Node& first, const Node& second) {
    return &RootOf(first) == &RootOf(second);
}

std::partial_ordering TreeOrder(const TreePoint& first, const TreePoint& second) {
    if (first.container.Get() == second.container.Get()) return first.offset <=> second.offset;
    const Branches branches = BranchesOf(*first.container, *second.container);
    if (!branches.commonAncestor) return std::partial_ordering::unordered;
    if (!branches.first) return IsOffsetBeforeChild(first.offset, *branches.second) ? std::partial_ordering::less : std::partial_ordering::greater;
    if (!branches.second) return IsOffsetBeforeChild(second.offset, *branches.first) ? std::partial_ordering::greater : std::partial_ordering::less;
    return NodeIndexOf(*branches.first) <=> NodeIndexOf(*branches.second);
}

std::partial_ordering TreeOrder(const TreePoint& point, const TreeSpan& span) {
    if (const auto order = TreeOrder(point, span.start); !std::is_gt(order)) return order;
    if (const auto order = TreeOrder(point, span.end); !std::is_lt(order)) return order;
    return std::partial_ordering::equivalent;
}

bool Contains(const TreeSpan& span, const TreePoint& point) {
    return std::is_lteq(TreeOrder(span.start, point)) && std::is_lteq(TreeOrder(point, span.end));
}

bool Intersects(const TreeSpan& span, const Node& node) {
    const std::optional<TreeSpan> selected = SpanSelecting(node);
    if (!selected) return IsInside(*span.start.container, node);
    return std::is_lt(TreeOrder(selected->start, span.end)) && std::is_lt(TreeOrder(span.start, selected->end));
}

std::optional<TreeSpan> SpanSelecting(const Node& node) {
    if (!node.parentNode) return std::nullopt;
    const Ref<Node> parent(node.parentNode);
    const std::uint32_t index = NodeIndexOf(node);
    return TreeSpan{{parent, index}, {parent, index + 1}};
}

String TextIn(const TreeSpan& span) {
    std::uint64_t length = 0;
    bool is8Bit = true;
    ForEachPartIn(span, [&](const WtfAbi::StringView& part) {
        length += part.length;
        is8Bit = is8Bit && (part.is8Bit || (part.length == 1 && WtfAbi::CodeUnitAt(part, 0) <= 0xff));
    });
    void* characters = nullptr;
    String text(WtfAbi::CreateUninitialized(static_cast<unsigned>(std::min<std::uint64_t>(length, std::numeric_limits<unsigned>::max())), is8Bit, characters));
    if (is8Bit) JoinPartsIn<unsigned char>(span, characters);
    else JoinPartsIn<char16_t>(span, characters);
    return text;
}

}
