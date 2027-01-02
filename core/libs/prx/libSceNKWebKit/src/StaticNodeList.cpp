/*
 * Copyright (C) 2007, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/StaticNodeList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/SelectorQueryExports.hpp"

#include "prx/libSceNKWebKit/include/FieldGettersExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"
#include "prx/libc/include/General.hpp"

#include <new>

using namespace NKWebKit;
using namespace WebCoreAbi;

namespace {

bool APS5_VABI IsNoSpecialList(const StaticNodeList*) { return false; }
std::size_t APS5_VABI MemoryCostOf(const StaticNodeList*) { return 0; }

constexpr NodeListVtable VirtualFunctions{
    _ZN7WebCore14StaticNodeListD1Ev, _ZN7WebCore14StaticNodeListD0Ev, _ZNK7WebCore14StaticNodeList6lengthEv, _ZNK7WebCore14StaticNodeList4itemEj,
    IsNoSpecialList, IsNoSpecialList, IsNoSpecialList, MemoryCostOf
};

}

StaticNodeList* Dom::CreateStaticNodeList(const std::vector<Element*>& elements) {
    auto* list = new (_ZN3WTF10fastMallocEm(sizeof(StaticNodeList))) StaticNodeList{&VirtualFunctions, nullptr, 1, WtfAbi::Vector<Node*>(static_cast<unsigned>(elements.size()))};
    for (Element* element : elements) {
        Retain(*element);
        list->nodes.append(element);
    }
    return list;
}

void Dom::ReleaseNodes(StaticNodeList& list) {
    if (list.wrapper) NotImplemented_nid_no_patch("JSC::WeakSet::deallocate");
    for (Node* node : list.nodes) Release(*node);
    list.nodes.clear();
}
