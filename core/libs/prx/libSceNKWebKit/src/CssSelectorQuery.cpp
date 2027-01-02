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

#include "prx/libSceNKWebKit/src/CssSelectorQuery.hpp"

#include "prx/libSceNKWebKit/src/CssSelectorMatcher.hpp"
#include "prx/libSceNKWebKit/src/CssSelectorParser.hpp"
#include "prx/libSceNKWebKit/src/CssTokenizer.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libc/include/General.hpp"

namespace NKWebKit::Css {

using namespace WebCoreAbi;

namespace {

template <typename TPredicate>
bool HasPart(const SelectorList& list, TPredicate isWanted) {
    for (const Selector* selector = list.First(); selector; selector = SelectorList::NextInList(selector)) {
        for (const Selector* simple = selector; simple; simple = simple->Next()) {
            if (isWanted(*simple) || (simple->Selectors() && HasPart(*simple->Selectors(), isWanted))) return true;
        }
    }
    return false;
}

bool IsCustomPseudoElement(const Selector& selector) {
    return selector.Is(PseudoElementType::WebkitCustom) || selector.Is(PseudoElementType::WebkitCustomLegacyPrefixed);
}

bool IsSwitchedOff(const Selector& selector) {
    return (selector.Is(PseudoClassType::Has) && Preferences::WasHasSwitchedOff()) || (selector.Is(PseudoClassType::FocusVisible) && Preferences::WasFocusVisibleSwitchedOff());
}

bool MatchesList(const SelectorList& list, const Element& element, const Node* scope) {
    for (const Selector* selector = list.First(); selector; selector = SelectorList::NextInList(selector)) {
        if (Matches(*selector, element, scope)) return true;
    }
    return false;
}

bool NamesNoElement(const SelectorList& list) {
    const Selector* selector = list.First();
    if (SelectorList::NextInList(selector) || selector->Next() || selector->Match() != MatchType::Tag) return false;
    return WtfAbi::EqualsLiteral(selector->Tag().m_localName, "*") && !WtfAbi::EqualsLiteral(selector->Tag().m_namespace, "*");
}

bool WantsEmptyId(const Selector& selector) {
    if (selector.Match() != MatchType::Exact || selector.IgnoresValueCase() || selector.Value()->length) return false;
    const WebCore::QualifiedNameImpl& name = *selector.Attribute().Get();
    return !name.m_prefix && !name.m_namespace && WtfAbi::EqualsLiteral(name.m_localName, "id");
}

bool LooksUpEmptyId(const ContainerNode& root, const SelectorList& list) {
    if (SelectorList::NextInList(list.First()) || !Dom::HasFlag(root, NodeFlagIsConnected) || Dom::InQuirksMode(Dom::DocumentOf(root))) return false;
    const Selector* simple = list.First();
    while (!WantsEmptyId(*simple) && simple->Next() && simple->Relation() == RelationType::Subselector) simple = simple->Next();
    return WantsEmptyId(*simple);
}

}

SelectorList ParseQuery(const Document& document, const WtfAbi::String& text) {
    SelectorContext context;
    context.isQuirky = Dom::InQuirksMode(document);
    context.isHtmlDocument = Dom::IsHtmlDocument(document);
    context.isFocusVisibleEnabled = true;
    context.isHasEnabled = true;
    const Tokenizer tokenizer(text);
    SelectorList list = SelectorParser::Parse(tokenizer.Range(), context);
    if (HasPart(list, IsSwitchedOff)) NotImplemented_nid_no_patch("WebCore::Settings::hasPseudoClassEnabled");
    return HasPart(list, IsCustomPseudoElement) ? SelectorList() : list;
}

std::vector<Element*> FindElements(ContainerNode& root, const SelectorList& list, bool isFirstOnly) {
    std::vector<Element*> found;
    if (NamesNoElement(list) || LooksUpEmptyId(root, list)) return found;
    const Node* scope = Dom::HasFlag(root, NodeFlagIsDocumentNode) ? nullptr : &root;
    for (const Node* node = Dom::NextInTree(root, &root); node; node = Dom::NextInTree(*node, &root)) {
        const auto* element = Dom::As<Element>(node);
        if (!element || !MatchesList(list, *element, scope)) continue;
        found.push_back(const_cast<Element*>(element));
        if (isFirstOnly) break;
    }
    return found;
}

bool MatchesQuery(const Element& element, const SelectorList& list) {
    return MatchesList(list, element, &element);
}

Element* FindClosest(Element& element, const SelectorList& list) {
    Element* ancestor = &element;
    while (ancestor && !MatchesList(list, *ancestor, &element)) ancestor = Dom::ParentElement(*ancestor);
    return ancestor;
}

}
