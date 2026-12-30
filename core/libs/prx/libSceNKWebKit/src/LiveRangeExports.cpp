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

#include "prx/libSceNKWebKit/include/LiveRangeExports.hpp"

#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"

#include <compare>

namespace {

using namespace NKWebKit::WebCoreAbi;
namespace Dom = NKWebKit::Dom;
using Dom::Checked;
using Dom::LiveRangeRef;
using Dom::RangeError;
using Dom::TreePoint;
using Dom::TreeSpan;
using NKWebKit::WtfAbi::String;

enum class NodePosition : std::uint8_t { Before, After, BeforeAndAfter, Inside };

using ComparisonResult = ExceptionOrNumber<std::int16_t>;
using PositionResult = ExceptionOrNumber<std::uint8_t>;

DomException ExceptionOf(RangeError error) {
    return {static_cast<std::int32_t>(error), nullptr};
}

ExceptionOrVoid ResultOf(RangeError error) {
    return error == RangeError::None ? ExceptionOrVoid() : ExceptionOrVoid(ExceptionOf(error));
}

PositionResult ResultOf(NodePosition position) {
    return PositionResult(static_cast<std::uint8_t>(position));
}

Document& CheckedDocument(Document* document, const char* function) {
    return Dom::RequireDocument(Checked(document, function));
}

const TreeSpan& CheckedSpan(const TreeSpan* span, const char* function) {
    const TreeSpan& checked = Checked(span, function);
    Dom::Readable(checked.start.container.Get(), function);
    Dom::Readable(checked.end.container.Get(), function);
    return checked;
}

}

extern "C" {

LiveRangeRef APS5_VABI _ZN7WebCore5Range6createERNS_8DocumentE(Document* document) {
    return Dom::CreateLiveRange(CheckedDocument(document, __func__));
}

LiveRangeRef APS5_VABI _ZN7WebCore8Document11createRangeEv(Document* self) {
    return Dom::CreateLiveRange(CheckedDocument(self, __func__));
}

LiveRangeRef APS5_VABI _ZNK7WebCore5Range10cloneRangeEv(const LiveRange* self) {
    const LiveRange& range = Checked(self, __func__);
    return Dom::CreateLiveRange(*range.ownerDocument, Dom::SpanOf(range));
}

LiveRangeRef APS5_VABI _ZN7WebCore15createLiveRangeERKNS_11SimpleRangeE(const TreeSpan* range) {
    const TreeSpan& span = CheckedSpan(range, __func__);
    return Dom::CreateLiveRange(Dom::RequireDocument(Dom::DocumentOf(*span.start.container)), span);
}

void APS5_VABI _ZN7WebCore5RangeD1Ev(LiveRange* self) {
    Dom::DestroyLiveRange(Checked(self, __func__));
}

void APS5_VABI _ZN7WebCore5RangeD2Ev(LiveRange* self) {
    Dom::DestroyLiveRange(Checked(self, __func__));
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range14setStartBeforeERNS_4NodeE(LiveRange* self, Node* node) {
    LiveRange& range = Checked(self, __func__);
    const std::optional<TreeSpan> span = Dom::SpanSelecting(Checked(node, __func__));
    return ResultOf(span ? Dom::SetStart(range, span->start) : RangeError::InvalidNodeType);
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range13setStartAfterERNS_4NodeE(LiveRange* self, Node* node) {
    LiveRange& range = Checked(self, __func__);
    const std::optional<TreeSpan> span = Dom::SpanSelecting(Checked(node, __func__));
    return ResultOf(span ? Dom::SetStart(range, span->end) : RangeError::InvalidNodeType);
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range12setEndBeforeERNS_4NodeE(LiveRange* self, Node* node) {
    LiveRange& range = Checked(self, __func__);
    const std::optional<TreeSpan> span = Dom::SpanSelecting(Checked(node, __func__));
    return ResultOf(span ? Dom::SetEnd(range, span->start) : RangeError::InvalidNodeType);
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range11setEndAfterERNS_4NodeE(LiveRange* self, Node* node) {
    LiveRange& range = Checked(self, __func__);
    const std::optional<TreeSpan> span = Dom::SpanSelecting(Checked(node, __func__));
    return ResultOf(span ? Dom::SetEnd(range, span->end) : RangeError::InvalidNodeType);
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range10selectNodeERNS_4NodeE(LiveRange* self, Node* node) {
    return ResultOf(Dom::SelectNode(Checked(self, __func__), Checked(node, __func__)));
}

ExceptionOrVoid APS5_VABI _ZN7WebCore5Range18selectNodeContentsERNS_4NodeE(LiveRange* self, Node* node) {
    return ResultOf(Dom::SelectNodeContents(Checked(self, __func__), Checked(node, __func__)));
}

void APS5_VABI _ZN7WebCore5Range8collapseEb(LiveRange* self, bool toStart) {
    Dom::Collapse(Checked(self, __func__), toStart);
}

ExceptionOrNumber<bool> APS5_VABI _ZN7WebCore5Range14isPointInRangeERNS_4NodeEj(LiveRange* self, Node* container, std::uint32_t offset) {
    const LiveRange& range = Checked(self, __func__);
    Node& node = Checked(container, __func__);
    if (const RangeError error = Dom::CheckPoint(node, offset); error != RangeError::None) {
        if (!Dom::IsInSameTree(node, *range.start.point.container)) return ExceptionOrNumber<bool>(false);
        return ExceptionOrNumber<bool>(ExceptionOf(error));
    }
    return ExceptionOrNumber<bool>(Dom::Contains(Dom::SpanOf(range), {Dom::Ref<Node>(&node), offset}));
}

ComparisonResult APS5_VABI _ZNK7WebCore5Range12comparePointERNS_4NodeEj(const LiveRange* self, Node* container, std::uint32_t offset) {
    const LiveRange& range = Checked(self, __func__);
    Node& node = Checked(container, __func__);
    if (const RangeError error = Dom::CheckPoint(node, offset); error != RangeError::None) {
        const bool isInSameTree = Dom::IsInSameTree(node, *range.start.point.container);
        return ComparisonResult(ExceptionOf(isInSameTree ? error : RangeError::WrongDocument));
    }
    const std::partial_ordering order = Dom::TreeOrder(TreePoint{Dom::Ref<Node>(&node), offset}, Dom::SpanOf(range));
    if (order == std::partial_ordering::unordered) return ComparisonResult(ExceptionOf(RangeError::WrongDocument));
    return ComparisonResult(static_cast<std::int16_t>(std::is_gt(order) - std::is_lt(order)));
}

PositionResult APS5_VABI _ZNK7WebCore5Range11compareNodeERNS_4NodeE(const LiveRange* self, Node* node) {
    const LiveRange& range = Checked(self, __func__);
    const Node& checked = Checked(node, __func__);
    if (!Dom::HasFlag(checked, NodeFlagIsConnected) || &Dom::DocumentOf(checked) != range.ownerDocument.Get()) return ResultOf(NodePosition::Before);
    const std::optional<TreeSpan> span = Dom::SpanSelecting(checked);
    if (!span) return PositionResult(ExceptionOf(RangeError::NotFound));
    const std::partial_ordering startOrder = Dom::TreeOrder(span->start, range.start.point);
    const std::partial_ordering endOrder = Dom::TreeOrder(span->end, range.end.point);
    if (std::is_gteq(startOrder) && std::is_lteq(endOrder)) return ResultOf(NodePosition::Inside);
    if (std::is_lteq(startOrder) && std::is_gteq(endOrder)) return ResultOf(NodePosition::BeforeAndAfter);
    if (std::is_lteq(startOrder)) return ResultOf(NodePosition::Before);
    if (std::is_gteq(endOrder)) return ResultOf(NodePosition::After);
    return PositionResult(ExceptionOf(RangeError::WrongDocument));
}

bool APS5_VABI _ZNK7WebCore5Range14intersectsNodeERNS_4NodeE(const LiveRange* self, Node* node) {
    const LiveRange& range = Checked(self, __func__);
    return Dom::Intersects(Dom::SpanOf(range), Checked(node, __func__));
}

String APS5_VABI _ZNK7WebCore5Range8toStringEv(const LiveRange* self) {
    return Dom::TextIn(Dom::SpanOf(Checked(self, __func__)));
}

TreeSpan APS5_VABI _ZN7WebCore15makeSimpleRangeERKNS_5RangeE(const LiveRange* range) {
    return Dom::SpanOf(Checked(range, __func__));
}

std::optional<TreeSpan> APS5_VABI _ZN7WebCore15makeSimpleRangeEPKNS_5RangeE(const LiveRange* range) {
    Dom::RequireWebKit613(__func__);
    if (!range) return std::nullopt;
    return Dom::SpanOf(Dom::Readable(range, __func__));
}

std::optional<TreeSpan> APS5_VABI _ZN7WebCore22makeRangeSelectingNodeERNS_4NodeE(Node* node) {
    return Dom::SpanSelecting(Checked(node, __func__));
}

}
