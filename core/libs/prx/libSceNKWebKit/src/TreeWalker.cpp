/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2000 Frederik Holljen (frederik.holljen@hig.no)
 * Copyright (C) 2001 Peter Kelly (pmk@post.com)
 * Copyright (C) 2006 Samuel Weinig (sam.weinig@gmail.com)
 * Copyright (C) 2004, 2008 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/TreeWalker.cpp@c55364d53f971f63a709976f168d932d558b8909
 * Derived from Source/WebCore/dom/Traversal.cpp@c55364d53f971f63a709976f168d932d558b8909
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

/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 *
 * Derived from Source/WebCore/dom/Node.h@c55364d53f971f63a709976f168d932d558b8909
 * Derived from Source/WebCore/dom/NodeTraversal.h@c55364d53f971f63a709976f168d932d558b8909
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/NodeTraversalExports.hpp"
#include "prx/libSceNKWebKit/include/TreeWalkerExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

namespace Dom = NKWebKit::Dom;

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::ExceptionOrNode;
using NKWebKit::WebCoreAbi::LastChild;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::NodeFilterAcceptResult;
using NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
using NKWebKit::WebCoreAbi::NodeRefCountIncrement;
using NKWebKit::WebCoreAbi::NodeVtable;
using NKWebKit::WebCoreAbi::TreeWalker;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::uint16_t FilterAccept = 1;
constexpr std::uint16_t FilterReject = 2;
constexpr std::uint16_t FilterSkip = 3;
constexpr std::int32_t InvalidStateError = 8;
constexpr std::int32_t ExistingExceptionError = 36;
constexpr std::int32_t CallbackExceptionThrown = 1;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

class NodePtr {
    Node* node;

public:
    explicit NodePtr(Node* value) : node(value) {
        if (node) Dom::Retain(*node);
    }

    NodePtr(const NodePtr&) = delete;
    NodePtr& operator=(const NodePtr&) = delete;

    ~NodePtr() noexcept(false) {
        if (node) Dom::Release(*node);
    }

    void Assign(Node* value) {
        if (value) Dom::Retain(*value);
        Node* old = std::exchange(node, value);
        if (old) Dom::Release(*old);
    }

    Node* Get() const { return node; }
    Node* Release() { return std::exchange(node, nullptr); }
};

Node* ParentNode(const Node* node, const char* caller) {
    return ReadGuest(&node->parentNode, caller);
}

Node* FirstChild(const Node* node, const char* caller) {
    if (!(ReadGuest(&node->nodeFlags, caller) & NodeFlagIsContainerNode)) return nullptr;
    return ReadGuest(&static_cast<const ContainerNode*>(node)->firstChild, caller);
}

Node* NextSkippingChildren(const Node* current, const Node* stayWithin, const char* caller) {
    if (current == stayWithin) return nullptr;
    if (Node* const next = ReadGuest(&current->next, caller)) return next;
    return _ZN7WebCore13NodeTraversal19nextAncestorSiblingERKNS_4NodeEPS2_(current, stayWithin);
}

std::int32_t NodeType(const Node* node, const char* caller) {
    const auto* const vtable = static_cast<const NodeVtable*>(ReadGuest(&node->vtable, caller));
    if (!vtable) GuestFault_nid_no_patch(caller);
    const auto nodeType = ReadGuest(&vtable->nodeType, caller);
    if (!nodeType) GuestFault_nid_no_patch(caller);
    return nodeType(node);
}

StringImpl* CreateMessage(const char* text) {
    auto created = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
    return std::exchange(created.impl, nullptr);
}

struct FilterResult {
    bool hasException;
    std::int32_t code;
    StringImpl* message;
    std::uint16_t value;
};

FilterResult Value(std::uint16_t value) {
    return {false, 0, nullptr, value};
}

class ActiveScope {
    TreeWalker& walker;
    const char* caller;
    bool previous;

public:
    ActiveScope(TreeWalker& value, const char* function) : walker(value), caller(function), previous(ReadGuest(&value.isActive, function)) {
        WriteGuest(&walker.isActive, true, caller);
    }

    ActiveScope(const ActiveScope&) = delete;
    ActiveScope& operator=(const ActiveScope&) = delete;

    ~ActiveScope() {
        WriteGuest(&walker.isActive, previous, caller);
    }
};

FilterResult AcceptNode(TreeWalker& walker, Node* node, const char* caller) {
    if (ReadGuest(&walker.isActive, caller)) return {true, InvalidStateError, CreateMessage("Recursive filters are not allowed"), 0};

    const std::int32_t nodeType = NodeType(node, caller);
    if (nodeType < 1 || nodeType > 32) throw std::invalid_argument("TreeWalker: unexpected node type");
    if (!((1u << (nodeType - 1)) & ReadGuest(&walker.whatToShow, caller))) return Value(FilterSkip);

    auto* const filter = ReadGuest(&walker.filter, caller);
    if (!filter) return Value(FilterAccept);

    const auto* const vtable = ReadGuest(&filter->vtable, caller);
    if (!vtable) GuestFault_nid_no_patch(caller);
    const auto acceptNode = ReadGuest(&vtable->acceptNode, caller);
    if (!acceptNode) GuestFault_nid_no_patch(caller);

    NodeFilterAcceptResult callbackResult;
    {
        ActiveScope isActive(walker, caller);
        callbackResult = acceptNode(filter, node);
    }
    if (!callbackResult.hasValue && callbackResult.type == CallbackExceptionThrown) return {true, ExistingExceptionError, nullptr, 0};
    if (!callbackResult.hasValue) throw std::runtime_error("TreeWalker: node filter could not be invoked");
    return Value(callbackResult.value);
}

void SetNode(ExceptionOrNode& result, Node* node, const char* caller) {
    WriteGuest(&result.value, node, caller);
    WriteGuest(&result.hasValue, true, caller);
}

void SetException(ExceptionOrNode& result, const FilterResult& filterResult, const char* caller) {
    WriteGuest(&result.exception.code, filterResult.code, caller);
    WriteGuest(&result.exception.message, filterResult.message, caller);
    WriteGuest(&result.hasValue, false, caller);
}

void RequireReleasable(const Node* old, const Node* replacement, const char* caller) {
    if (old != replacement && ReadGuest(&old->refCountAndParentBit, caller) == NodeRefCountIncrement) Dom::RequireDestructible(*old);
}

void ReplaceCurrent(TreeWalker& walker, NodePtr& node, const char* caller) {
    Node* old = ReadGuest(&walker.current, caller);
    RequireReleasable(old, node.Get(), caller);
    Node* const replacement = node.Release();
    WriteGuest(&walker.current, replacement, caller);
    Dom::Release(*old);
}

TreeWalker& Walker(TreeWalker* self, ExceptionOrNode* result, const char* function, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(function) + ": null TreeWalker");
    if (!result) throw std::invalid_argument(std::string(function) + ": null result");
    RequireWritable(self, sizeof(*self), caller);
    RequireWritable(result, sizeof(*result), caller);
    return *self;
}

void ParentNodeImpl(TreeWalker& walker, ExceptionOrNode& result, const char* caller) {
    NodePtr node(ReadGuest(&walker.current, caller));
    Node* const root = ReadGuest(&walker.root, caller);
    while (node.Get() != root) {
        node.Assign(ParentNode(node.Get(), caller));
        if (!node.Get()) return SetNode(result, nullptr, caller);

        const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
        if (filterResult.hasException) return SetException(result, filterResult, caller);

        if (filterResult.value == FilterAccept) {
            ReplaceCurrent(walker, node, caller);
            return SetNode(result, ReadGuest(&walker.current, caller), caller);
        }
    }
    SetNode(result, nullptr, caller);
}

template<bool First>
void ChildImpl(TreeWalker& walker, ExceptionOrNode& result, const char* caller) {
    auto childOf = [caller](const Node* node) { return First ? FirstChild(node, caller) : LastChild(*node); };
    auto siblingOf = [caller](const Node* node) { return First ? ReadGuest(&node->next, caller) : ReadGuest(&node->previous, caller); };
    Node* const current = ReadGuest(&walker.current, caller);
    Node* const root = ReadGuest(&walker.root, caller);

    for (NodePtr node(childOf(current)); node.Get();) {
        const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
        if (filterResult.hasException) return SetException(result, filterResult, caller);

        switch (filterResult.value) {
        case FilterAccept:
            ReplaceCurrent(walker, node, caller);
            return SetNode(result, ReadGuest(&walker.current, caller), caller);
        case FilterSkip:
            if (Node* const child = childOf(node.Get())) {
                node.Assign(child);
                continue;
            }
            break;
        case FilterReject:
            break;
        }
        do {
            if (Node* const sibling = siblingOf(node.Get())) {
                node.Assign(sibling);
                break;
            }
            Node* parent = ParentNode(node.Get(), caller);
            if (!parent || parent == root || parent == current) return SetNode(result, nullptr, caller);
            node.Assign(parent);
        } while (node.Get());
    }
    SetNode(result, nullptr, caller);
}

template<bool Next>
void SiblingImpl(TreeWalker& walker, ExceptionOrNode& result, const char* caller) {
    auto siblingOf = [caller](const Node* node) { return Next ? ReadGuest(&node->next, caller) : ReadGuest(&node->previous, caller); };
    auto childOf = [caller](const Node* node) { return Next ? FirstChild(node, caller) : LastChild(*node); };

    NodePtr node(ReadGuest(&walker.current, caller));
    Node* const root = ReadGuest(&walker.root, caller);
    if (node.Get() == root) return SetNode(result, nullptr, caller);

    while (true) {
        for (NodePtr sibling(siblingOf(node.Get())); sibling.Get();) {
            const FilterResult filterResult = AcceptNode(walker, sibling.Get(), caller);
            if (filterResult.hasException) return SetException(result, filterResult, caller);

            if (filterResult.value == FilterAccept) {
                ReplaceCurrent(walker, sibling, caller);
                return SetNode(result, ReadGuest(&walker.current, caller), caller);
            }
            node.Assign(sibling.Get());
            sibling.Assign(childOf(sibling.Get()));
            if (filterResult.value == FilterReject || !sibling.Get()) sibling.Assign(siblingOf(node.Get()));
        }
        node.Assign(ParentNode(node.Get(), caller));
        if (!node.Get() || node.Get() == root) return SetNode(result, nullptr, caller);

        const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
        if (filterResult.hasException) return SetException(result, filterResult, caller);

        if (filterResult.value == FilterAccept) return SetNode(result, nullptr, caller);
    }
}

void PreviousNodeImpl(TreeWalker& walker, ExceptionOrNode& result, const char* caller) {
    NodePtr node(ReadGuest(&walker.current, caller));
    Node* const root = ReadGuest(&walker.root, caller);
    while (node.Get() != root) {
        while (Node* previousSibling = ReadGuest(&node.Get()->previous, caller)) {
            node.Assign(previousSibling);

            const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
            if (filterResult.hasException) return SetException(result, filterResult, caller);

            std::uint16_t acceptNodeResult = filterResult.value;
            if (acceptNodeResult == FilterReject) continue;
            while (Node* lastChild = LastChild(*node.Get())) {
                node.Assign(lastChild);

                const FilterResult childResult = AcceptNode(walker, node.Get(), caller);
                if (childResult.hasException) return SetException(result, childResult, caller);

                acceptNodeResult = childResult.value;
                if (acceptNodeResult == FilterReject) break;
            }
            if (acceptNodeResult == FilterAccept) {
                ReplaceCurrent(walker, node, caller);
                return SetNode(result, ReadGuest(&walker.current, caller), caller);
            }
        }
        if (node.Get() == root) return SetNode(result, nullptr, caller);
        Node* parent = ParentNode(node.Get(), caller);
        if (!parent) return SetNode(result, nullptr, caller);
        node.Assign(parent);

        const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
        if (filterResult.hasException) return SetException(result, filterResult, caller);

        if (filterResult.value == FilterAccept) {
            ReplaceCurrent(walker, node, caller);
            return SetNode(result, ReadGuest(&walker.current, caller), caller);
        }
    }
    SetNode(result, nullptr, caller);
}

void NextNodeImpl(TreeWalker& walker, ExceptionOrNode& result, const char* caller) {
    NodePtr node(ReadGuest(&walker.current, caller));
    Node* const root = ReadGuest(&walker.root, caller);
    while (true) {
        bool descend = false;
        while (Node* firstChild = FirstChild(node.Get(), caller)) {
            node.Assign(firstChild);

            const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
            if (filterResult.hasException) return SetException(result, filterResult, caller);

            if (filterResult.value == FilterAccept) {
                ReplaceCurrent(walker, node, caller);
                return SetNode(result, ReadGuest(&walker.current, caller), caller);
            }
            if (filterResult.value == FilterReject) break;
        }
        while (Node* nextSibling = NextSkippingChildren(node.Get(), root, caller)) {
            node.Assign(nextSibling);

            const FilterResult filterResult = AcceptNode(walker, node.Get(), caller);
            if (filterResult.hasException) return SetException(result, filterResult, caller);

            if (filterResult.value == FilterAccept) {
                ReplaceCurrent(walker, node, caller);
                return SetNode(result, ReadGuest(&walker.current, caller), caller);
            }
            if (filterResult.value == FilterSkip) {
                descend = true;
                break;
            }
        }
        if (!descend) return SetNode(result, nullptr, caller);
    }
}

}

extern "C" {

void APS5_VABI _ZN7WebCore10TreeWalker14setCurrentNodeERNS_4NodeE(TreeWalker* self, Node* node) {
    const char* const caller = __func__;
    if (!self) throw std::invalid_argument("TreeWalker::setCurrentNode: null TreeWalker");
    if (!node) throw std::invalid_argument("TreeWalker::setCurrentNode: null node");
    RequireWritable(self, sizeof(*self), caller);
    RequireWritable(node, sizeof(*node), caller);
    Node* old = ReadGuest(&self->current, caller);
    RequireReleasable(old, node, caller);
    Dom::Retain(*node);
    WriteGuest(&self->current, node, caller);
    Dom::Release(*old);
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker10parentNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::parentNode", caller);
    ParentNodeImpl(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker10firstChildEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::firstChild", caller);
    ChildImpl<true>(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker9lastChildEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::lastChild", caller);
    ChildImpl<false>(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker15previousSiblingEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::previousSibling", caller);
    SiblingImpl<false>(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker11nextSiblingEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::nextSibling", caller);
    SiblingImpl<true>(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker12previousNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::previousNode", caller);
    PreviousNodeImpl(walker, *result, caller);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker8nextNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    const char* const caller = __func__;
    TreeWalker& walker = Walker(self, result, "TreeWalker::nextNode", caller);
    NextNodeImpl(walker, *result, caller);
    return result;
}

}
