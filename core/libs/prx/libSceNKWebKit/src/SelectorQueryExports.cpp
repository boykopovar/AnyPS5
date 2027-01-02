/*
 * Copyright (C) 2011-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2014 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Derived from Source/WebCore/dom/SelectorQuery.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/CssSelectorQuery.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"

using namespace NKWebKit;
using namespace WebCoreAbi;
using Dom::Checked;
using WtfAbi::String;

namespace {

constexpr DomException SyntaxError{9, nullptr};

template <typename TValue, typename TNode, typename TAnswer>
ExceptionOr<TValue> Answer(TNode* self, const String* text, const char* function, TAnswer answer) {
    TNode& node = Checked(self, function);
    const Css::SelectorList list = Css::ParseQuery(Dom::DocumentOf(node), Checked(text, function));
    return list.IsEmpty() ? ExceptionOr<TValue>(SyntaxError) : ExceptionOr<TValue>(answer(node, list));
}

}

extern "C" {

ExceptionOr<Element*> APS5_VABI _ZN7WebCore13ContainerNode13querySelectorERKN3WTF6StringE(ContainerNode* self, const String* selectors) {
    return Answer<Element*>(self, selectors, __func__, [](ContainerNode& root, const Css::SelectorList& list) {
        const auto found = Css::FindElements(root, list, true);
        return found.empty() ? nullptr : found.front();
    });
}

ExceptionOr<StaticNodeList*> APS5_VABI _ZN7WebCore13ContainerNode16querySelectorAllERKN3WTF6StringE(ContainerNode* self, const String* selectors) {
    return Answer<StaticNodeList*>(self, selectors, __func__, [](ContainerNode& root, const Css::SelectorList& list) {
        return Dom::CreateStaticNodeList(Css::FindElements(root, list, false));
    });
}

ExceptionOr<bool> APS5_VABI _ZN7WebCore7Element7matchesERKN3WTF6StringE(Element* self, const String* selector) {
    return Answer<bool>(self, selector, __func__, Css::MatchesQuery);
}

ExceptionOr<Element*> APS5_VABI _ZN7WebCore7Element7closestERKN3WTF6StringE(Element* self, const String* selector) {
    return Answer<Element*>(self, selector, __func__, Css::FindClosest);
}

Node* APS5_VABI _ZNK7WebCore14StaticNodeList4itemEj(const StaticNodeList* self, std::uint32_t index) {
    const auto& nodes = Checked(self, __func__).nodes;
    return index < nodes.size ? nodes[index] : nullptr;
}

void APS5_VABI _ZN7WebCore14StaticNodeListD0Ev(StaticNodeList* self) {
    Dom::ReleaseNodes(Checked(self, __func__));
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN7WebCore14StaticNodeListD1Ev(StaticNodeList* self) {
    Dom::ReleaseNodes(Checked(self, __func__));
}

}
