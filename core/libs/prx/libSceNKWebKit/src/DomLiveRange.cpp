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

/*
 * Copyright (C) 2008-2020 Apple Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/dom/RangeBoundaryPoint.h@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/DomLiveRange.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <new>
#include <vector>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

void APS5_VABI DestroyRange(LiveRange* self) {
    DestroyLiveRange(*self);
}

void APS5_VABI DeleteRange(LiveRange* self) {
    DestroyLiveRange(*self);
    _ZN3WTF8fastFreeEPv(self);
}

Node* APS5_VABI StartContainer(const LiveRange* self) {
    return self->start.point.container.Get();
}

std::uint32_t APS5_VABI StartOffset(const LiveRange* self) {
    return self->start.point.offset;
}

Node* APS5_VABI EndContainer(const LiveRange* self) {
    return self->end.point.container.Get();
}

std::uint32_t APS5_VABI EndOffset(const LiveRange* self) {
    return self->end.point.offset;
}

bool APS5_VABI IsCollapsed(const LiveRange* self) {
    return StartContainer(self) == EndContainer(self) && StartOffset(self) == EndOffset(self);
}

bool APS5_VABI IsLiveRange(const LiveRange*) {
    return true;
}

constexpr LiveRangeVtable VirtualTable{DestroyRange, DeleteRange, StartContainer, StartOffset, EndContainer, EndOffset, IsCollapsed, IsLiveRange};

void RequireNoSelection(const LiveRange& range) {
    if (range.isAssociatedWithSelection != 0) NotImplemented_nid_no_patch("WebCore::FrameSelection::updateFromAssociatedLiveRange");
}

void Detach(LiveRange& range) {
    auto& ranges = range.ownerDocument->ranges;
    if (auto* entry = ranges.Find(&range)) ranges.Remove(entry);
}

void MoveToDocument(LiveRange& range, Document& document) {
    if (range.ownerDocument.Get() == &document) return;
    Detach(range);
    range.ownerDocument = Ref<Document>(&document);
    document.ranges.Add(&range);
}

RangeError SetPoint(LiveRange& range, LiveRangePoint& changed, LiveRangePoint& other, const TreePoint& point) {
    if (const RangeError error = CheckPoint(*point.container, point.offset); error != RangeError::None) return error;
    RequireNoSelection(range);
    changed = {point, Ref<Node>(point.offset ? ChildAt(*point.container, point.offset - 1) : nullptr)};
    if (!std::is_lteq(TreeOrder(range.start.point, range.end.point))) other = changed;
    MoveToDocument(range, DocumentOf(*range.start.point.container));
    return RangeError::None;
}

template <typename TFunction>
void ForEachPoint(const Document& document, TFunction function) {
    document.ranges.ForEach([&function](const auto& entry) {
        function(entry.object->start);
        function(entry.object->end);
    });
}

}

LiveRangeRef::~LiveRangeRef() {
    if (range && !--range->refCount) range->vtable->deletingDestructor(range);
}

LiveRangeRef CreateLiveRange(Document& document) {
    LiveRangeRef range(*new (_ZN3WTF10fastMallocEm(sizeof(LiveRange))) LiveRange{});
    range->vtable = &VirtualTable;
    range->ownerDocument = Ref<Document>(&document);
    range->start.point.container = Ref<Node>(&document);
    range->end.point.container = Ref<Node>(&document);
    document.ranges.Add(range.Get());
    return range;
}

LiveRangeRef CreateLiveRange(Document& document, const TreeSpan& span) {
    LiveRangeRef range = CreateLiveRange(document);
    SetStart(*range, span.start);
    SetEnd(*range, span.end);
    return range;
}

void DestroyLiveRange(LiveRange& range) {
    Detach(range);
    range.~LiveRange();
}

TreeSpan SpanOf(const LiveRange& range) {
    return {range.start.point, range.end.point};
}

RangeError CheckPoint(const Node& container, std::uint32_t offset) {
    switch (TypeOf(container)) {
    case NodeType::Unknown:
        NotImplemented_nid_no_patch("WebCore::Node::nodeType");
    case NodeType::DocumentType:
        return RangeError::InvalidNodeType;
    case NodeType::Text:
    case NodeType::Comment:
        return offset > ContentLengthOf(container) ? RangeError::IndexSize : RangeError::None;
    case NodeType::Element:
    case NodeType::Attribute:
    case NodeType::Document:
    case NodeType::DocumentFragment:
        break;
    }
    return offset && !ChildAt(container, offset - 1) ? RangeError::IndexSize : RangeError::None;
}

RangeError SetStart(LiveRange& range, const TreePoint& point) {
    return SetPoint(range, range.start, range.end, point);
}

RangeError SetEnd(LiveRange& range, const TreePoint& point) {
    return SetPoint(range, range.end, range.start, point);
}

RangeError SelectNode(LiveRange& range, const Node& node) {
    const std::optional<TreeSpan> span = SpanSelecting(node);
    if (!span) return RangeError::InvalidNodeType;
    if (const RangeError error = SetStart(range, span->start); error != RangeError::None) return error;
    return SetEnd(range, span->end);
}

RangeError SelectNodeContents(LiveRange& range, Node& node) {
    if (TypeOf(node) == NodeType::DocumentType) return RangeError::InvalidNodeType;
    RequireNoSelection(range);
    const auto* container = As<ContainerNode>(&node);
    range.start = {{Ref<Node>(&node), 0}, nullptr};
    range.end = {{Ref<Node>(&node), ContentLengthOf(node)}, Ref<Node>(container ? container->lastChild : nullptr)};
    MoveToDocument(range, DocumentOf(node));
    return RangeError::None;
}

void Collapse(LiveRange& range, bool toStart) {
    RequireNoSelection(range);
    if (toStart) range.end = range.start;
    else range.start = range.end;
}

void UpdateRangesBeforeRemoving(const Document& document, const Node& node) {
    ForEachPoint(document, [&node](LiveRangePoint& position) {
        if (position.childBefore.Get() == &node) {
            --position.point.offset;
            position.childBefore = Ref<Node>(node.previous);
        } else if (IsInside(*position.point.container, node)) {
            position = {{Ref<Node>(node.parentNode), NodeIndexOf(node)}, Ref<Node>(node.previous)};
        }
    });
}

void UpdateRangesBeforeRemovingChildren(const Document& document, ContainerNode& container) {
    ForEachPoint(document, [&container](LiveRangePoint& position) {
        if (IsInside(*position.point.container, container)) position = {{Ref<Node>(&container), 0}, nullptr};
    });
}

void MoveRangesOfDetachedTree(Document& oldDocument, Document& newDocument, const Node& root) {
    std::vector<LiveRange*> movedRanges;
    oldDocument.ranges.ForEach([&](const auto& entry) {
        if (IsInside(*entry.object->start.point.container, root)) movedRanges.push_back(entry.object);
    });
    for (LiveRange* range : movedRanges) MoveToDocument(*range, newDocument);
}

}
