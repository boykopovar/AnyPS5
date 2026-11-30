// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/Node.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/ContainerNode.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/TreeScope.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/dom/ShadowRoot.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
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
 * Copyright (C) 2006-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Nikolas Zimmermann <zimmermann@kde.org>
 * Copyright (C) 2007 Rob Buis <buis@kde.org>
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
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/NodeTreeQueriesExports.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::NodeFlagIsConnected;
using NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
using NKWebKit::WebCoreAbi::NodeFlagIsDocumentNode;
using NKWebKit::WebCoreAbi::NodeFlagIsInShadowTree;
using NKWebKit::WebCoreAbi::NodeFlagIsShadowRoot;
using NKWebKit::WebCoreAbi::ShadowRootOffsetHost;
using NKWebKit::WebCoreAbi::TreeScope;
using NKWebKit::WebCoreAbi::TreeScopeOffsetRootNode;
using NKWebKit::WebCoreAbi::WeakPtrImplOffsetPointer;

constexpr std::size_t ContainerNodeOffsetFirstChild = sizeof(Node);

template<typename T>
T ReadMember(const void* object, std::size_t offset, const char* function) {
    if (!object) throw std::invalid_argument(std::string(function) + ": null object");
    T value{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, static_cast<const unsigned char*>(object) + offset, sizeof(T));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(std::string(function) + ": unreadable object");
    return value;
}

std::uint32_t Flags(const Node* node, const char* function) {
    return ReadMember<std::uint32_t>(node, offsetof(Node, nodeFlags), function);
}

bool HasFlag(const Node* node, std::uint32_t flag, const char* function) {
    return (Flags(node, function) & flag) != 0;
}

ContainerNode* ParentNode(const Node* node, const char* function) {
    return ReadMember<ContainerNode*>(node, offsetof(Node, parentNode), function);
}

const TreeScope* GetTreeScope(const Node* node, const char* function) {
    return ReadMember<const TreeScope*>(node, offsetof(Node, treeScope), function);
}

ContainerNode* RootNode(const TreeScope* scope, const char* function) {
    return ReadMember<ContainerNode*>(scope, TreeScopeOffsetRootNode, function);
}

Node* FirstChild(const Node* node, const char* function) {
    if (!HasFlag(node, NodeFlagIsContainerNode, function)) return nullptr;
    return ReadMember<Node*>(node, ContainerNodeOffsetFirstChild, function);
}

Node* Host(const Node* shadowRoot, const char* function) {
    const void* impl = ReadMember<const void*>(shadowRoot, ShadowRootOffsetHost, function);
    if (!impl) return nullptr;
    return ReadMember<Node*>(impl, WeakPtrImplOffsetPointer, function);
}

Node* ParentOrShadowHostNode(const Node* node, const char* function) {
    if (HasFlag(node, NodeFlagIsShadowRoot, function)) return Host(node, function);
    return ParentNode(node, function);
}

const Node* ContainingShadowRoot(const Node* node, const char* function) {
    const ContainerNode* root = RootNode(GetTreeScope(node, function), function);
    return HasFlag(root, NodeFlagIsShadowRoot, function) ? root : nullptr;
}

Node* ShadowHost(const Node* node, const char* function) {
    if (const Node* root = ContainingShadowRoot(node, function)) return Host(root, function);
    return nullptr;
}

Node* AncestorInScope(const TreeScope* scope, Node* node, const char* function) {
    for (; node; node = ShadowHost(node, function)) {
        if (GetTreeScope(node, function) == scope) return node;
        if (!HasFlag(node, NodeFlagIsInShadowTree, function)) return nullptr;
    }
    return nullptr;
}

}

extern "C" {

std::uint32_t APS5_VABI _ZNK7WebCore4Node16computeNodeIndexEv(const Node* self) {
    std::uint32_t count = 0;
    for (const Node* sibling = ReadMember<Node*>(self, offsetof(Node, previous), __func__); sibling;
         sibling = ReadMember<Node*>(sibling, offsetof(Node, previous), __func__))
        ++count;
    return count;
}

std::uint32_t APS5_VABI _ZNK7WebCore13ContainerNode15countChildNodesEv(const ContainerNode* self) {
    std::uint32_t count = 0;
    for (const Node* child = ReadMember<Node*>(self, ContainerNodeOffsetFirstChild, __func__); child;
         child = ReadMember<Node*>(child, offsetof(Node, next), __func__))
        ++count;
    return count;
}

bool APS5_VABI _ZNK7WebCore4Node14isDescendantOfERKS0_(const Node* self, const Node* other) {
    if (HasFlag(other, NodeFlagIsDocumentNode, __func__)) {
        if (RootNode(GetTreeScope(self, __func__), __func__) != other) return false;
        const std::uint32_t flags = Flags(self, __func__);
        return !(flags & NodeFlagIsDocumentNode) && (flags & NodeFlagIsConnected);
    }
    if (!FirstChild(other, __func__)) return false;
    if (HasFlag(self, NodeFlagIsConnected, __func__) != HasFlag(other, NodeFlagIsConnected, __func__)) return false;
    for (const Node* ancestor = ParentNode(self, __func__); ancestor; ancestor = ParentNode(ancestor, __func__)) {
        if (ancestor == other) return true;
    }
    return false;
}

bool APS5_VABI _ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_(const Node* self, const Node* node) {
    for (; node; node = ParentOrShadowHostNode(node, __func__)) {
        if (node == self) return true;
    }
    return false;
}

Node* APS5_VABI _ZNK7WebCore4Node10shadowHostEv(const Node* self) {
    return ShadowHost(self, __func__);
}

Node* APS5_VABI _ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE(const TreeScope* self, Node* node) {
    return AncestorInScope(self, node, __func__);
}

Node* APS5_VABI _ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE(const TreeScope* self, Node* element) {
    return AncestorInScope(self, element, __func__);
}

}
