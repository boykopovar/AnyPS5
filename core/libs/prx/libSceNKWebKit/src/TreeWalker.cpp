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

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#elif defined(__linux__)
#include <fstream>
#endif

namespace {

using NKWebKit::WebCoreAbi::ContainerNode;
using NKWebKit::WebCoreAbi::ExceptionOrNode;
using NKWebKit::WebCoreAbi::Node;
using NKWebKit::WebCoreAbi::NodeFilter;
using NKWebKit::WebCoreAbi::NodeFilterAcceptResult;
using NKWebKit::WebCoreAbi::NodeFilterVtable;
using NKWebKit::WebCoreAbi::NodeFlagIsContainerNode;
using NKWebKit::WebCoreAbi::NodeVtable;
using NKWebKit::WebCoreAbi::TreeWalker;
using NKWebKit::WtfAbi::StringImpl;

constexpr std::uint32_t RefCountIncrement = 2;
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

struct GuestWriteScope {
    ErrnoGuard savedErrno;
    GuestArena::HostWrite guard;
    bool ok = false;

    GuestWriteScope(void* address, std::size_t bytes) : guard(address, bytes) {
        ok = address != nullptr && guard.Open() && GuestWritable_nid_no_patch(address, bytes);
    }
};

bool ComputeMemberAddress(const void* base, std::size_t offset, std::size_t bytes, std::uintptr_t& out) {
    if (!base || bytes == 0) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const std::uintptr_t memberAddress = address + offset;
    if (bytes - 1 > std::numeric_limits<std::uintptr_t>::max() - memberAddress) return false;
    out = memberAddress;
    return true;
}

template<typename T>
bool CopyIn(const void* source, T& out) {
    if (!source) return false;
    const ErrnoGuard guard;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, sizeof(T));
    return GuestReadable_nid_no_patch(source, sizeof(T)) &&
        GuestCopyIn_nid_no_patch(&out, source, sizeof(T));
}

template<typename Member, typename Base>
bool CopyInMember(const Base* base, std::size_t offset, Member& out) {
    std::uintptr_t address = 0;
    if (!ComputeMemberAddress(base, offset, sizeof(Member), address)) return false;
    return CopyIn(reinterpret_cast<const void*>(address), out);
}

template<typename T>
bool CopyOut(void* destination, const T& value) {
    const GuestWriteScope scope(destination, sizeof(T));
    return scope.ok && GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

template<typename Member, typename Base>
bool CopyOutMember(Base* base, std::size_t offset, const Member& value) {
    std::uintptr_t address = 0;
    if (!ComputeMemberAddress(base, offset, sizeof(Member), address)) return false;
    return CopyOut(reinterpret_cast<void*>(address), value);
}

void RequireWritable(void* address, std::size_t bytes, const std::string& message) {
    const GuestWriteScope scope(address, bytes);
    if (!scope.ok) throw std::invalid_argument(message);
}

void RequireWritableMember(void* base, std::size_t offset, std::size_t bytes, const std::string& message) {
    std::uintptr_t address = 0;
    if (!ComputeMemberAddress(base, offset, bytes, address)) throw std::invalid_argument(message);
    RequireWritable(reinterpret_cast<void*>(address), bytes, message);
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space <= dash + 1) continue;
        char* endFirst = nullptr;
        char* endSecond = nullptr;
        const auto start = std::strtoull(line.c_str(), &endFirst, 16);
        const auto end = std::strtoull(line.c_str() + dash + 1, &endSecond, 16);
        if (endFirst != line.c_str() + dash || endSecond != line.c_str() + space) continue;
        if (target < start || target >= end) continue;
        return space + 3 < line.size() && line[space + 3] == 'x';
    }
    return false;
#elif defined(__EMSCRIPTEN__)
    return true;
#else
    NotImplemented_nid_no_patch("TreeWalker::IsExecutableAddress");
#endif
}

TreeWalker ReadTreeWalker(const TreeWalker* self, const char* function) {
    TreeWalker copy{};
    if (!CopyIn(self, copy)) throw std::invalid_argument(std::string(function) + ": unreadable TreeWalker");
    return copy;
}

Node ReadNode(const Node* node, const char* message) {
    Node copy{};
    if (!CopyIn(node, copy)) throw std::invalid_argument(message);
    return copy;
}

NodeFilter ReadNodeFilter(const NodeFilter* filter) {
    NodeFilter copy{};
    if (!CopyIn(filter, copy)) throw std::invalid_argument("TreeWalker: unreadable node filter");
    return copy;
}

void RefNode(Node* node) {
    const Node copy = ReadNode(node, "TreeWalker: unreadable node");
    if (copy.refCountAndParentBit > std::numeric_limits<std::uint32_t>::max() - RefCountIncrement)
        throw std::invalid_argument("TreeWalker: node refcount overflow");
    const std::uint32_t updated = copy.refCountAndParentBit + RefCountIncrement;
    if (!CopyOutMember(node, offsetof(Node, refCountAndParentBit), updated))
        throw std::invalid_argument("TreeWalker: unwritable node");
}

void DerefNode(Node* node) {
    const Node copy = ReadNode(node, "TreeWalker: unreadable node");
    if (copy.refCountAndParentBit < RefCountIncrement)
        throw std::invalid_argument("TreeWalker: invalid node refcount");
    const std::uint32_t updatedRefCount = copy.refCountAndParentBit - RefCountIncrement;
    if (!updatedRefCount) NotImplemented_nid_no_patch("_ZN7WebCore4Node14removedLastRefEv");
    if (!CopyOutMember(node, offsetof(Node, refCountAndParentBit), updatedRefCount))
        throw std::invalid_argument("TreeWalker: unwritable node");
}

class NodePtr {
    Node* node;

public:
    explicit NodePtr(Node* value) : node(value) {
        if (node) RefNode(node);
    }

    NodePtr(const NodePtr&) = delete;
    NodePtr& operator=(const NodePtr&) = delete;

    ~NodePtr() noexcept(false) {
        if (!node) return;
        if (std::uncaught_exceptions() > 0) {
            try {
                DerefNode(node);
            } catch (...) {
            }
            return;
        }
        DerefNode(node);
    }

    void Assign(Node* value) {
        if (value) RefNode(value);
        Node* old = std::exchange(node, value);
        if (old) {
            try {
                DerefNode(old);
            } catch (...) {
                if (value) {
                    try {
                        DerefNode(value);
                    } catch (...) {
                    }
                }
                node = old;
                throw;
            }
        }
    }

    Node* Get() const { return node; }
    Node* Release() { return std::exchange(node, nullptr); }
};

Node* ParentNode(const Node* node) {
    return ReadNode(node, "TreeWalker: unreadable node").parentNode;
}

Node* NextSiblingOf(const Node* node) {
    return ReadNode(node, "TreeWalker: unreadable node").next;
}

Node* PreviousSiblingOf(const Node* node) {
    return ReadNode(node, "TreeWalker: unreadable node").previous;
}

Node* FirstChild(const Node* node) {
    const Node copy = ReadNode(node, "TreeWalker: unreadable node");
    if (!(copy.nodeFlags & NodeFlagIsContainerNode)) return nullptr;
    ContainerNode container{};
    if (!CopyIn(static_cast<const ContainerNode*>(node), container))
        throw std::invalid_argument("TreeWalker: unreadable container node");
    return container.firstChild;
}

Node* LastChildOf(const Node* node) {
    const Node copy = ReadNode(node, "TreeWalker: unreadable node");
    if (!(copy.nodeFlags & NodeFlagIsContainerNode)) return nullptr;
    ContainerNode container{};
    if (!CopyIn(static_cast<const ContainerNode*>(node), container))
        throw std::invalid_argument("TreeWalker: unreadable container node");
    return container.lastChild;
}

Node* NextSkippingChildren(const Node* current, const Node* stayWithin) {
    if (current == stayWithin) return nullptr;
    const Node copy = ReadNode(current, "TreeWalker: unreadable node");
    if (copy.next) return copy.next;
    return _ZN7WebCore13NodeTraversal19nextAncestorSiblingERKNS_4NodeEPS2_(current, stayWithin);
}

std::int32_t NodeType(const Node* node) {
    const Node copy = ReadNode(node, "TreeWalker: unreadable node");
    using NodeTypeFn = std::int32_t (APS5_VABI*)(const Node*);
    NodeTypeFn nodeType = nullptr;
    if (!CopyInMember(static_cast<const NodeVtable*>(copy.vtable), offsetof(NodeVtable, nodeType), nodeType) ||
        !IsExecutableAddress(reinterpret_cast<const void*>(nodeType)))
        throw std::invalid_argument("TreeWalker: invalid node vtable");
    return nodeType(node);
}

StringImpl* CreateMessage(const char* text) {
    auto created = _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
    return std::exchange(created.impl, nullptr);
}

struct FilterResult {
    bool hasException;
    std::int32_t code;
    const char* message;
    std::uint16_t value;
};

FilterResult Value(std::uint16_t value) {
    return {false, 0, nullptr, value};
}

class ActiveScope {
    TreeWalker* walker;
    bool previous;

public:
    ActiveScope(TreeWalker* value, bool prior) : walker(value), previous(prior) {
        constexpr bool active = true;
        if (!CopyOutMember(walker, offsetof(TreeWalker, isActive), active))
            throw std::invalid_argument("TreeWalker: unwritable TreeWalker");
    }

    ActiveScope(const ActiveScope&) = delete;
    ActiveScope& operator=(const ActiveScope&) = delete;

    ~ActiveScope() noexcept {
        try {
            static_cast<void>(CopyOutMember(walker, offsetof(TreeWalker, isActive), previous));
        } catch (...) {
        }
    }
};

FilterResult AcceptNode(TreeWalker* walker, Node* node) {
    const TreeWalker walkerCopy = ReadTreeWalker(walker, "TreeWalker");
    if (walkerCopy.isActive) return {true, InvalidStateError, "Recursive filters are not allowed", 0};

    const std::int32_t nodeType = NodeType(node);
    if (nodeType < 1 || nodeType > 32) throw std::invalid_argument("TreeWalker: unexpected node type");
    if (!((1u << (nodeType - 1)) & walkerCopy.whatToShow)) return Value(FilterSkip);

    const TreeWalker postNodeType = ReadTreeWalker(walker, "TreeWalker");
    if (!postNodeType.filter) return Value(FilterAccept);

    const NodeFilter filterCopy = ReadNodeFilter(postNodeType.filter);
    using AcceptNodeFn = NodeFilterAcceptResult (APS5_VABI*)(NodeFilter*, Node*);
    AcceptNodeFn acceptNode = nullptr;
    if (!CopyInMember(filterCopy.vtable, offsetof(NodeFilterVtable, acceptNode), acceptNode) ||
        !IsExecutableAddress(reinterpret_cast<const void*>(acceptNode)))
        throw std::invalid_argument("TreeWalker: invalid node filter");

    NodeFilterAcceptResult callbackResult{};
    {
        ActiveScope isActive(walker, postNodeType.isActive);
        callbackResult = acceptNode(postNodeType.filter, node);
    }
    if (!callbackResult.hasValue && callbackResult.type == CallbackExceptionThrown) return {true, ExistingExceptionError, nullptr, 0};
    if (!callbackResult.hasValue) throw std::runtime_error("TreeWalker: node filter could not be invoked");
    return Value(callbackResult.value);
}

void SetNode(ExceptionOrNode* result, Node* node) {
    ExceptionOrNode value{};
    value.value = node;
    value.hasValue = true;
    if (!CopyOut(result, value)) throw std::invalid_argument("TreeWalker: unwritable result");
}

void SetException(ExceptionOrNode* result, const FilterResult& filterResult) {
    RequireWritable(result, sizeof(ExceptionOrNode), "TreeWalker: unwritable result");
    ExceptionOrNode value{};
    value.exception.code = filterResult.code;
    value.exception.message = filterResult.message ? CreateMessage(filterResult.message) : nullptr;
    value.hasValue = false;
    if (!CopyOut(result, value)) throw std::invalid_argument("TreeWalker: unwritable result");
}

void CommitCurrentAndSetNode(TreeWalker* walker, ExceptionOrNode* result, NodePtr& node) {
    const TreeWalker walkerCopy = ReadTreeWalker(walker, "TreeWalker");
    Node* old = walkerCopy.current;
    Node* replacement = node.Get();
    const Node oldCopy = ReadNode(old, "TreeWalker: unreadable current node");
    RequireWritableMember(old, offsetof(Node, refCountAndParentBit), sizeof(std::uint32_t), "TreeWalker: unwritable current node");
    if (oldCopy.refCountAndParentBit < RefCountIncrement)
        throw std::invalid_argument("TreeWalker: invalid node refcount");
    if (old != replacement && oldCopy.refCountAndParentBit - RefCountIncrement == 0)
        NotImplemented_nid_no_patch("_ZN7WebCore4Node14removedLastRefEv");
    RequireWritableMember(walker, offsetof(TreeWalker, current), sizeof(Node*), "TreeWalker: unwritable TreeWalker");
    SetNode(result, replacement);
    if (!CopyOutMember(walker, offsetof(TreeWalker, current), replacement))
        throw std::invalid_argument("TreeWalker: unwritable TreeWalker");
    try {
        DerefNode(old);
    } catch (...) {
        bool restored = false;
        try {
            restored = CopyOutMember(walker, offsetof(TreeWalker, current), old);
        } catch (...) {
        }
        if (!restored) node.Release();
        throw;
    }
    node.Release();
}

void ValidateWalkerAndResult(TreeWalker* self, ExceptionOrNode* result, const char* function) {
    if (!self) throw std::invalid_argument(std::string(function) + ": null TreeWalker");
    if (!result) throw std::invalid_argument(std::string(function) + ": null result");
    static_cast<void>(ReadTreeWalker(self, function));
    RequireWritable(self, sizeof(TreeWalker), std::string(function) + ": unwritable TreeWalker");
    RequireWritable(result, sizeof(ExceptionOrNode), std::string(function) + ": unwritable result");
}

void ParentNodeImpl(TreeWalker* walker, ExceptionOrNode* result) {
    NodePtr node(ReadTreeWalker(walker, "TreeWalker::parentNode").current);
    while (node.Get() != ReadTreeWalker(walker, "TreeWalker::parentNode").root) {
        node.Assign(ParentNode(node.Get()));
        if (!node.Get()) return SetNode(result, nullptr);

        const FilterResult filterResult = AcceptNode(walker, node.Get());
        if (filterResult.hasException) return SetException(result, filterResult);

        if (filterResult.value == FilterAccept) {
            CommitCurrentAndSetNode(walker, result, node);
            return;
        }
    }
    SetNode(result, nullptr);
}

template<bool First>
void ChildImpl(TreeWalker* walker, ExceptionOrNode* result, const char* function) {
    auto childOf = [](const Node* node) { return First ? FirstChild(node) : LastChildOf(node); };
    auto siblingOf = [](const Node* node) { return First ? NextSiblingOf(node) : PreviousSiblingOf(node); };

    for (NodePtr node(childOf(ReadTreeWalker(walker, function).current)); node.Get();) {
        const FilterResult filterResult = AcceptNode(walker, node.Get());
        if (filterResult.hasException) return SetException(result, filterResult);

        switch (filterResult.value) {
        case FilterAccept:
            CommitCurrentAndSetNode(walker, result, node);
            return;
        case FilterSkip:
            if (Node* child = childOf(node.Get())) {
                node.Assign(child);
                continue;
            }
            break;
        case FilterReject:
            break;
        }
        do {
            if (Node* sibling = siblingOf(node.Get())) {
                node.Assign(sibling);
                break;
            }
            Node* parent = ParentNode(node.Get());
            const TreeWalker currentWalker = ReadTreeWalker(walker, function);
            if (!parent || parent == currentWalker.root || parent == currentWalker.current) return SetNode(result, nullptr);
            node.Assign(parent);
        } while (node.Get());
    }
    SetNode(result, nullptr);
}

template<bool Next>
void SiblingImpl(TreeWalker* walker, ExceptionOrNode* result, const char* function) {
    auto siblingOf = [](const Node* node) { return Next ? NextSiblingOf(node) : PreviousSiblingOf(node); };
    auto childOf = [](const Node* node) { return Next ? FirstChild(node) : LastChildOf(node); };

    const TreeWalker initial = ReadTreeWalker(walker, function);
    NodePtr node(initial.current);
    if (node.Get() == initial.root) return SetNode(result, nullptr);

    while (true) {
        for (NodePtr sibling(siblingOf(node.Get())); sibling.Get();) {
            const FilterResult filterResult = AcceptNode(walker, sibling.Get());
            if (filterResult.hasException) return SetException(result, filterResult);

            if (filterResult.value == FilterAccept) {
                CommitCurrentAndSetNode(walker, result, sibling);
                return;
            }
            node.Assign(sibling.Get());
            sibling.Assign(childOf(sibling.Get()));
            if (filterResult.value == FilterReject || !sibling.Get()) sibling.Assign(siblingOf(node.Get()));
        }
        node.Assign(ParentNode(node.Get()));
        if (!node.Get() || node.Get() == ReadTreeWalker(walker, function).root) return SetNode(result, nullptr);

        const FilterResult filterResult = AcceptNode(walker, node.Get());
        if (filterResult.hasException) return SetException(result, filterResult);

        if (filterResult.value == FilterAccept) return SetNode(result, nullptr);
    }
}

void PreviousNodeImpl(TreeWalker* walker, ExceptionOrNode* result) {
    NodePtr node(ReadTreeWalker(walker, "TreeWalker::previousNode").current);
    while (node.Get() != ReadTreeWalker(walker, "TreeWalker::previousNode").root) {
        while (Node* previousSibling = PreviousSiblingOf(node.Get())) {
            node.Assign(previousSibling);

            const FilterResult filterResult = AcceptNode(walker, node.Get());
            if (filterResult.hasException) return SetException(result, filterResult);

            std::uint16_t acceptNodeResult = filterResult.value;
            if (acceptNodeResult == FilterReject) continue;
            while (Node* lastChild = LastChildOf(node.Get())) {
                node.Assign(lastChild);

                const FilterResult childResult = AcceptNode(walker, node.Get());
                if (childResult.hasException) return SetException(result, childResult);

                acceptNodeResult = childResult.value;
                if (acceptNodeResult == FilterReject) break;
            }
            if (acceptNodeResult == FilterAccept) {
                CommitCurrentAndSetNode(walker, result, node);
                return;
            }
        }
        if (node.Get() == ReadTreeWalker(walker, "TreeWalker::previousNode").root) return SetNode(result, nullptr);
        Node* parent = ParentNode(node.Get());
        if (!parent) return SetNode(result, nullptr);
        node.Assign(parent);

        const FilterResult filterResult = AcceptNode(walker, node.Get());
        if (filterResult.hasException) return SetException(result, filterResult);

        if (filterResult.value == FilterAccept) {
            CommitCurrentAndSetNode(walker, result, node);
            return;
        }
    }
    SetNode(result, nullptr);
}

void NextNodeImpl(TreeWalker* walker, ExceptionOrNode* result) {
    NodePtr node(ReadTreeWalker(walker, "TreeWalker::nextNode").current);
    while (true) {
        bool descend = false;
        while (Node* firstChild = FirstChild(node.Get())) {
            node.Assign(firstChild);

            const FilterResult filterResult = AcceptNode(walker, node.Get());
            if (filterResult.hasException) return SetException(result, filterResult);

            if (filterResult.value == FilterAccept) {
                CommitCurrentAndSetNode(walker, result, node);
                return;
            }
            if (filterResult.value == FilterReject) break;
        }
        while (Node* nextSibling = NextSkippingChildren(node.Get(), ReadTreeWalker(walker, "TreeWalker::nextNode").root)) {
            node.Assign(nextSibling);

            const FilterResult filterResult = AcceptNode(walker, node.Get());
            if (filterResult.hasException) return SetException(result, filterResult);

            if (filterResult.value == FilterAccept) {
                CommitCurrentAndSetNode(walker, result, node);
                return;
            }
            if (filterResult.value == FilterSkip) {
                descend = true;
                break;
            }
        }
        if (!descend) return SetNode(result, nullptr);
    }
}

}

extern "C" {

void APS5_VABI _ZN7WebCore10TreeWalker14setCurrentNodeERNS_4NodeE(TreeWalker* self, Node* node) {
    if (!self) throw std::invalid_argument("TreeWalker::setCurrentNode: null TreeWalker");
    if (!node) throw std::invalid_argument("TreeWalker::setCurrentNode: null node");
    const TreeWalker walkerCopy = ReadTreeWalker(self, "TreeWalker::setCurrentNode");
    RequireWritable(self, sizeof(TreeWalker), "TreeWalker::setCurrentNode: unwritable TreeWalker");
    const Node newNodeCopy = ReadNode(node, "TreeWalker::setCurrentNode: unreadable node");
    RequireWritableMember(node, offsetof(Node, refCountAndParentBit), sizeof(std::uint32_t), "TreeWalker::setCurrentNode: unwritable node");
    if (newNodeCopy.refCountAndParentBit > std::numeric_limits<std::uint32_t>::max() - RefCountIncrement)
        throw std::invalid_argument("TreeWalker::setCurrentNode: node refcount overflow");
    Node* old = walkerCopy.current;
    const Node oldCopy = ReadNode(old, "TreeWalker::setCurrentNode: unreadable current node");
    RequireWritableMember(old, offsetof(Node, refCountAndParentBit), sizeof(std::uint32_t), "TreeWalker::setCurrentNode: unwritable current node");
    if (oldCopy.refCountAndParentBit < RefCountIncrement)
        throw std::invalid_argument("TreeWalker::setCurrentNode: invalid node refcount");
    if (old != node && oldCopy.refCountAndParentBit - RefCountIncrement == 0)
        NotImplemented_nid_no_patch("_ZN7WebCore4Node14removedLastRefEv");
    RefNode(node);
    if (!CopyOutMember(self, offsetof(TreeWalker, current), node)) {
        try {
            DerefNode(node);
        } catch (...) {
        }
        throw std::invalid_argument("TreeWalker::setCurrentNode: unwritable TreeWalker");
    }
    try {
        DerefNode(old);
    } catch (...) {
        bool restored = false;
        try {
            restored = CopyOutMember(self, offsetof(TreeWalker, current), old);
        } catch (...) {
        }
        if (restored) {
            try {
                DerefNode(node);
            } catch (...) {
            }
        }
        throw;
    }
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker10parentNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::parentNode");
    ParentNodeImpl(self, result);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker10firstChildEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::firstChild");
    ChildImpl<true>(self, result, "TreeWalker::firstChild");
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker9lastChildEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::lastChild");
    ChildImpl<false>(self, result, "TreeWalker::lastChild");
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker15previousSiblingEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::previousSibling");
    SiblingImpl<false>(self, result, "TreeWalker::previousSibling");
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker11nextSiblingEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::nextSibling");
    SiblingImpl<true>(self, result, "TreeWalker::nextSibling");
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker12previousNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::previousNode");
    PreviousNodeImpl(self, result);
    return result;
}

ExceptionOrNode* APS5_VABI _ZN7WebCore10TreeWalker8nextNodeEv(ExceptionOrNode* result, TreeWalker* self) {
    ValidateWalkerAndResult(self, result, "TreeWalker::nextNode");
    NextNodeImpl(self, result);
    return result;
}

}
