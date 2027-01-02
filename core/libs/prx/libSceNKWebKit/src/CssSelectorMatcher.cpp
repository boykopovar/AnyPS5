/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 2004-2005 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2006, 2007 Nicholas Shanks (webkit@nickshanks.com)
 * Copyright (C) 2005-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Alexey Proskuryakov <ap@webkit.org>
 * Copyright (C) 2007, 2008 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (c) 2011, Code Aurora Forum. All rights reserved.
 * Copyright (C) Research In Motion Limited 2011. All rights reserved.
 * Copyright (C) 2014 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Derived from Source/WebCore/css/SelectorChecker.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2014-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2014 Dhi Aurrahman <diorahman@rockybars.com>
 *
 * Derived from Source/WebCore/css/SelectorCheckerTestFunctions.h@5b9a715490246c58c0957c2d1e8102c5f965d98f
 * as changed in WebKit-800.zip, https://www.playstation.com/en-us/oss/ps5/webkit/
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
 *           (C) 2004-2005 Allan Sandfeld Jensen (kde@carewolf.com)
 * Copyright (C) 2006, 2007 Nicholas Shanks (webkit@nickshanks.com)
 * Copyright (C) 2005-2012, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Alexey Proskuryakov <ap@webkit.org>
 * Copyright (C) 2007, 2008 Eric Seidel <eric@webkit.org>
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (c) 2011, Code Aurora Forum. All rights reserved.
 * Copyright (C) Research In Motion Limited 2011. All rights reserved.
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/style/RuleFeature.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2003, 2004, 2005, 2006, 2007, 2008 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLDocument.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Portions are Copyright (C) 2002 Netscape Communications Corporation.
 * Other contributors: David Baron <dbaron@fas.harvard.edu>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Alternatively, the document type parsing portions of this file may be used
 * under the terms of either the Mozilla Public License Version 1.1, found at
 * http://www.mozilla.org/MPL/ (the "MPL") or the GNU General Public
 * License Version 2.0, found at http://www.fsf.org/copyleft/gpl.html
 * (the "GPL"), in which case the provisions of the MPL or the GPL are
 * applicable instead of those above.  If you wish to allow use of your
 * version of this file only under the terms of one of those two
 * licenses (the MPL or the GPL) and not to allow others to use your
 * version of this file under the LGPL, indicate your decision by
 * deleting the provisions above and replace them with the notice and
 * other provisions required by the MPL or the GPL, as the case may be.
 * If you do not delete the provisions above, a recipient may use your
 * version of this file under any of the LGPL, the MPL or the GPL.
 */

#include "prx/libSceNKWebKit/src/CssSelectorMatcher.hpp"

#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/ElementStates.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace NKWebKit::Css {

using namespace WebCoreAbi;
using Dom::HasFlag;
using WtfAbi::StringImpl;

namespace {

constexpr unsigned MaximumDepth = 1000;

enum class Outcome : std::uint8_t { Matches, FailsHere, FailsForSiblings, FailsCompletely };
enum class Place : std::uint8_t { Itself, Sibling, Child, Descendant, DescendantOfSibling };

bool IsStar(const StringImpl* name) { return WtfAbi::EqualsLiteral(name, "*"); }

bool IsHtml(const Element& element) { return HasFlag(element, NodeFlagIsHTMLElement); }
bool IsInHtmlDocument(const Element& element) { return IsHtml(element) && Dom::IsHtmlDocument(Dom::DocumentOf(element)); }

const Element* Next(const Element& element) { return Dom::NextElementSibling(element); }

const Element* Previous(const Element& element) {
    const Node* node = element.previous;
    while (node && !HasFlag(*node, NodeFlagIsElementNode)) node = node->previous;
    return static_cast<const Element*>(node);
}

bool HasSameType(const Element& left, const Element& right) {
    return left.tagName->m_localName == right.tagName->m_localName && left.tagName->m_namespace == right.tagName->m_namespace;
}

template <typename TPredicate>
int CountSiblings(const Element& element, bool isBackward, TPredicate counts) {
    int count = 0;
    for (const Element* sibling = &element; (sibling = isBackward ? Next(*sibling) : Previous(*sibling));) count += counts(*sibling);
    return count;
}

bool MatchesTag(const Selector& selector, const Element& element) {
    const WebCore::QualifiedNameImpl& tag = selector.Tag();
    const StringImpl* localName = IsInHtmlDocument(element) ? selector.TagLowercaseLocalName() : tag.m_localName;
    if (localName != element.tagName->m_localName && !IsStar(localName)) return false;
    return tag.m_namespace == element.tagName->m_namespace || IsStar(tag.m_namespace);
}

bool HasCaseInsensitiveValues(const WebCore::QualifiedNameImpl& name) {
    constexpr std::string_view Names[] = {
        "accept-charset", "accept", "align", "alink", "axis", "bgcolor", "charset", "checked", "clear", "codetype", "color", "compact",
        "declare", "defer", "dir", "disabled", "enctype", "face", "frame", "hreflang", "http-equiv", "lang", "language", "link", "media",
        "method", "multiple", "nohref", "noresize", "noshade", "nowrap", "readonly", "rel", "rev", "rules", "scope", "scrolling", "selected",
        "shape", "target", "text", "type", "valign", "valuetype", "vlink"
    };
    return !name.m_prefix && !name.m_namespace && std::ranges::any_of(Names, [&](std::string_view known) { return WtfAbi::EqualsLiteral(name.m_localName, known); });
}

bool EqualsPart(const TextView& text, unsigned start, const TextView& part, bool ignoresCase) {
    if (start > text.length || part.length > text.length - start) return false;
    for (unsigned index = 0; index < part.length; ++index) {
        const char16_t left = text[start + index];
        const char16_t right = part[index];
        if (left != right && !(ignoresCase && ToAsciiLower(left) == ToAsciiLower(right))) return false;
    }
    return true;
}

bool ContainsWord(const TextView& text, const TextView& word, bool ignoresCase) {
    for (unsigned index = 0; index < word.length; ++index) {
        if (IsSpace(word[index])) return false;
    }
    for (unsigned start = 0; start + word.length <= text.length; ++start) {
        const unsigned end = start + word.length;
        const bool isWord = (!start || IsSpace(text[start - 1])) && (end == text.length || IsSpace(text[end]));
        if (isWord && EqualsPart(text, start, word, ignoresCase)) return true;
    }
    return false;
}

bool HasClass(const Element& element, const StringImpl& name) {
    const TextView names(WtfAbi::ViewOf(Dom::AttributeValue(element, Markup::NodeName::classAttr)));
    return ContainsWord(names, WtfAbi::ViewOf(&name), Dom::InQuirksMode(Dom::DocumentOf(element)));
}

bool ContainsText(const TextView& text, const TextView& part, bool ignoresCase) {
    for (unsigned start = 0; start + part.length <= text.length; ++start) {
        if (EqualsPart(text, start, part, ignoresCase)) return true;
    }
    return false;
}

bool MatchesValue(MatchType match, const TextView& value, const TextView& wanted, bool ignoresCase) {
    const bool startsEqual = EqualsPart(value, 0, wanted, ignoresCase);
    switch (match) {
    case MatchType::Set:
        return true;
    case MatchType::Exact:
        return value.length == wanted.length && startsEqual;
    case MatchType::Hyphen:
        return startsEqual && (value.length == wanted.length || value[wanted.length] == '-');
    case MatchType::List:
        return !wanted.IsEmpty() && ContainsWord(value, wanted, ignoresCase);
    case MatchType::Contain:
        return !wanted.IsEmpty() && ContainsText(value, wanted, ignoresCase);
    case MatchType::Begin:
        return !wanted.IsEmpty() && startsEqual;
    case MatchType::End:
        return !wanted.IsEmpty() && value.length >= wanted.length && EqualsPart(value, value.length - wanted.length, wanted, ignoresCase);
    default:
        NotImplemented_nid_no_patch("WebCore::attributeValueMatches");
    }
}

bool MatchesAttribute(const Selector& selector, const Element& element) {
    Dom::SynchronizeAllAttributes(element);
    const WebCore::QualifiedNameImpl& wanted = *selector.Attribute().Get();
    const StringImpl* localName = IsHtml(element) ? selector.AttributeLowercaseLocalName() : wanted.m_localName;
    const bool ignoresCase = selector.IgnoresValueCase() || (IsInHtmlDocument(element) && HasCaseInsensitiveValues(wanted));
    const TextView wantedValue(WtfAbi::ViewOf(selector.Value()));
    return std::ranges::any_of(Dom::AttributesOf(element), [&](const Attribute& attribute) {
        const bool isNamed = attribute.name->m_localName == localName && (attribute.name->m_namespace == wanted.m_namespace || IsStar(wanted.m_prefix));
        return isNamed && MatchesValue(selector.Match(), WtfAbi::ViewOf(attribute.value), wantedValue, ignoresCase);
    });
}

unsigned EndOfSubtag(const TextView& tag, unsigned start) {
    while (start < tag.length && tag[start] != '-') ++start;
    return std::min(start, tag.length);
}

bool ConsumeSubtag(const TextView& language, const TextView& wanted, unsigned& position) {
    const bool isAny = wanted == TextView("*");
    unsigned start = position;
    do {
        if (start > 0) ++start;
        const unsigned end = EndOfSubtag(language, start);
        if (start > end) return false;
        const TextView subtag = language.Part(start, end - start);
        const bool isEqual = subtag.length == wanted.length && EqualsPart(subtag, 0, wanted, true);
        if (!isAny && (start ? subtag.length == 1 : !isEqual)) return false;
        if (isEqual || isAny) {
            position = end;
            return true;
        }
        start = end;
    } while (start < language.length);
    return false;
}

bool MatchesLanguage(const Element& element, const WtfAbi::Vector<WtfAbi::String>& ranges) {
    const TextView language(Dom::LanguageOf(element));
    if (language.IsEmpty()) return false;
    for (const WtfAbi::String& text : ranges) {
        const TextView range(text);
        if (range.IsEmpty()) continue;
        if (range == TextView("*")) return true;
        unsigned position = 0;
        unsigned start = 0;
        bool isMatched = true;
        do {
            if (start > 0) ++start;
            if (start > language.length) return false;
            const unsigned end = EndOfSubtag(range, start);
            isMatched = ConsumeSubtag(language, range.Part(start, end - start), position);
            if (isMatched && !end) NotImplemented_nid_no_patch("WebCore::matchesLangPseudoClass");
            start = end;
        } while (isMatched && start < range.length);
        if (isMatched) return true;
    }
    return false;
}

bool IsEmpty(const Element& element) {
    for (const Node* child = element.firstChild; child; child = child->next) {
        if (HasFlag(*child, NodeFlagIsElementNode)) return false;
        if (Dom::IsText(*child) && static_cast<const CharacterData*>(child)->data->length) return false;
    }
    return true;
}

bool HasFragment(const Document& document) {
    const WtfAbi::URL& url = document.url;
    return Dom::LoadedPageOf(document) && url.impl && url.impl->length > url.queryEnd + 1;
}

bool HasFocus(const Element& element) {
    const Document& document = Dom::DocumentOf(element);
    const bool mayTakeFocus = Dom::LoadedPageOf(document) && Dom::UnsupportedStateOf(document).hasAutofocus;
    if (document.focusedElement || mayTakeFocus || HasFragment(document)) NotImplemented_nid_no_patch("WebCore::Document::setFocusedElement");
    return false;
}

bool IsTarget(const Element& element) {
    const Document& document = Dom::DocumentOf(element);
    if (HasFragment(document)) NotImplemented_nid_no_patch("WebCore::Document::setCSSTarget");
    return &element == document.cssTarget;
}

bool IsWindowInactive(const Element& element) {
    Dom::RequireNoPage(Dom::DocumentOf(element), "WebCore::FocusController::isActive");
    return false;
}

bool HasMediaState(const Element& element) {
    if (Dom::HasElementName(element, Dom::ElementName::HTML_audio) || Dom::HasElementName(element, Dom::ElementName::HTML_video)) {
        NotImplemented_nid_no_patch("WebCore::HTMLMediaElement::paused");
    }
    return false;
}

bool IsLink(const Element& element) {
    return HasFlag(element, NodeFlagIsLink);
}

bool MatchesState(PseudoClassType type, const Element& element) {
    using enum PseudoClassType;
    switch (type) {
    case Checked:
        return Dom::IsChecked(element);
    case Default:
        return Dom::IsDefault(element);
    case Defined:
        return !(element.rareDataWithBitfields & RareDataCustomElementUndefined);
    case Disabled:
        return Dom::IsDisabled(element);
    case Enabled:
        return Dom::CanBeDisabled(element) && !Dom::IsDisabled(element);
    case Indeterminate:
        return Dom::IsIndeterminate(element);
    case InRange:
        return Dom::IsInRange(element);
    case OutOfRange:
        Dom::IsInRange(element);
        return false;
    case Invalid:
        return Dom::ValidityOf(element) == Dom::Validity::Invalid;
    case Valid:
        return Dom::ValidityOf(element) == Dom::Validity::Valid;
    case Optional:
        return Dom::IsOptional(element);
    case Required:
        return Dom::IsRequired(element);
    case PlaceholderShown:
        return Dom::ShowsPlaceholder(element);
    case ReadOnly:
        return !Dom::IsReadWrite(element);
    case ReadWrite:
        return Dom::IsReadWrite(element);
    case AnyLink:
    case AnyLinkDeprecated:
    case Link:
        return IsLink(element);
    case Focus:
    case FocusVisible:
    case FocusWithin:
        return HasFocus(element);
    case Target:
        return IsTarget(element);
    case WindowInactive:
        return IsWindowInactive(element);
    case Buffering:
    case Muted:
    case Paused:
    case Playing:
    case Seeking:
    case Stalled:
    case VolumeLocked:
        return HasMediaState(element);
    case Active:
    case AnimatingFullScreenTransition:
    case Autofill:
    case AutofillAndObscured:
    case AutofillStrongPassword:
    case AutofillStrongPasswordViewable:
    case CornerPresent:
    case Decrement:
    case Dir:
    case DoubleButton:
    case Drag:
    case End:
    case FullPageMedia:
    case FullScreen:
    case FullScreenAncestor:
    case FullScreenControlsHidden:
    case FullScreenDocument:
    case Future:
    case Horizontal:
    case Host:
    case Hover:
    case Increment:
    case ModalDialog:
    case NoButton:
    case Past:
    case Role:
    case SingleButton:
    case Start:
    case Vertical:
    case Visited:
        return false;
    default:
        NotImplemented_nid_no_patch("WebCore::SelectorChecker::checkOne");
    }
}

Place PlaceOf(const Selector& relative) {
    Place place = Place::Itself;
    for (const Selector* simple = &relative; simple->Next(); simple = simple->Next()) {
        const bool isBeside = place == Place::Itself || place == Place::Sibling;
        switch (simple->Relation()) {
        case RelationType::Subselector:
            break;
        case RelationType::Child:
            place = isBeside ? Place::Child : Place::Descendant;
            break;
        case RelationType::DescendantSpace:
            place = Place::Descendant;
            break;
        case RelationType::DirectAdjacent:
        case RelationType::IndirectAdjacent:
            place = isBeside ? Place::Sibling : Place::DescendantOfSibling;
            break;
        default:
            NotImplemented_nid_no_patch("WebCore::Style::computeHasPseudoClassMatchElement");
        }
    }
    return place;
}

class Matcher {
public:
    Matcher(const Node* scopeNode, unsigned startDepth) : scope(scopeNode), depth(startDepth) {}

    Outcome Match(const Selector& first, const Element& element) const;

private:
    Outcome matchCombinator(RelationType relation, const Selector& left, const Element& element) const;
    bool matchesSimple(const Selector& selector, const Element& element) const;
    bool matchesPseudoClass(const Selector& selector, const Element& element) const;
    bool matchesPosition(const Selector& selector, const Element& element) const;
    bool matchesCount(const Selector& selector, const Element& element, bool isBackward, bool isOfType) const;
    bool matchesAny(const SelectorList& list, const Element& element) const;
    bool matchesHas(const Selector& relative, const Element& element) const;

    const Node* scope;
    mutable unsigned depth;
};

Outcome Matcher::Match(const Selector& first, const Element& element) const {
    if (depth == MaximumDepth) NotImplemented_nid_no_patch("WebCore::SelectorChecker::matchRecursively");
    ++depth;
    const Selector* selector = &first;
    Outcome outcome = Outcome::Matches;
    for (; outcome == Outcome::Matches; selector = selector->Next()) {
        if (!matchesSimple(*selector, element)) outcome = Outcome::FailsHere;
        else if (!selector->Next()) break;
        else if (selector->Relation() != RelationType::Subselector) {
            outcome = matchCombinator(selector->Relation(), *selector->Next(), element);
            break;
        }
    }
    --depth;
    return outcome;
}

Outcome Matcher::matchCombinator(RelationType relation, const Selector& left, const Element& element) const {
    switch (relation) {
    case RelationType::DescendantSpace:
        for (const Element* ancestor = Dom::ParentElement(element); ancestor; ancestor = Dom::ParentElement(*ancestor)) {
            const Outcome outcome = Match(left, *ancestor);
            if (outcome == Outcome::Matches || outcome == Outcome::FailsCompletely) return outcome;
        }
        return Outcome::FailsCompletely;
    case RelationType::Child: {
        const Element* parent = Dom::ParentElement(element);
        if (!parent) return Outcome::FailsCompletely;
        const Outcome outcome = Match(left, *parent);
        return outcome == Outcome::Matches || outcome == Outcome::FailsCompletely ? outcome : Outcome::FailsForSiblings;
    }
    case RelationType::DirectAdjacent: {
        const Element* sibling = Previous(element);
        return sibling ? Match(left, *sibling) : Outcome::FailsForSiblings;
    }
    case RelationType::IndirectAdjacent:
        for (const Element* sibling = Previous(element); sibling; sibling = Previous(*sibling)) {
            const Outcome outcome = Match(left, *sibling);
            if (outcome != Outcome::FailsHere) return outcome;
        }
        return Outcome::FailsForSiblings;
    default:
        NotImplemented_nid_no_patch("WebCore::SelectorChecker::matchRecursively");
    }
}

bool Matcher::matchesSimple(const Selector& selector, const Element& element) const {
    switch (selector.Match()) {
    case MatchType::Tag:
        return MatchesTag(selector, element);
    case MatchType::Class:
        return HasClass(element, *selector.Value());
    case MatchType::Id:
        return element.elementData && element.elementData->idForStyleResolution == selector.Value();
    case MatchType::PseudoClass:
        return matchesPseudoClass(selector, element);
    case MatchType::PseudoElement:
        return false;
    default:
        return MatchesAttribute(selector, element);
    }
}

bool Matcher::matchesPseudoClass(const Selector& selector, const Element& element) const {
    using enum PseudoClassType;
    switch (const PseudoClassType type = selector.PseudoClass()) {
    case Not:
        return !matchesAny(*selector.Selectors(), element);
    case Any:
    case Is:
    case Matches:
    case Where:
        return matchesAny(*selector.Selectors(), element);
    case Has:
        for (const Selector* relative = selector.Selectors()->First(); relative; relative = SelectorList::NextInList(relative)) {
            if (matchesHas(*relative, element)) return true;
        }
        return false;
    case Empty:
        return IsEmpty(element);
    case Lang:
        return MatchesLanguage(element, *selector.Arguments());
    case Root:
        return &element == Dom::DocumentElementOf(Dom::DocumentOf(element));
    case Scope:
    case RelativeScope:
        return &element == (scope ? scope : Dom::DocumentElementOf(Dom::DocumentOf(element)));
    case FirstChild:
    case FirstOfType:
    case LastChild:
    case LastOfType:
    case NthChild:
    case NthLastChild:
    case NthLastOfType:
    case NthOfType:
    case OnlyChild:
    case OnlyOfType:
        return (Dom::ParentElement(element) || ProgramWebKitVersion() == WebKitVersion::V616) && matchesPosition(selector, element);
    default:
        return MatchesState(type, element);
    }
}

bool Matcher::matchesPosition(const Selector& selector, const Element& element) const {
    using enum PseudoClassType;
    const auto isTwin = [&](const Element& sibling) { return HasSameType(sibling, element); };
    const Element* const parent = Dom::ParentElement(element);
    const bool isParsed = !parent || HasFlag(*parent, NodeFlagIsParsingChildrenFinished);
    switch (selector.PseudoClass()) {
    case FirstChild:
        return !Previous(element);
    case LastChild:
        return isParsed && !Next(element);
    case OnlyChild:
        return isParsed && !Previous(element) && !Next(element);
    case FirstOfType:
        return !CountSiblings(element, false, isTwin);
    case LastOfType:
        return isParsed && !CountSiblings(element, true, isTwin);
    case OnlyOfType:
        return isParsed && !CountSiblings(element, false, isTwin) && !CountSiblings(element, true, isTwin);
    case NthOfType:
        return selector.MatchesNth(1 + CountSiblings(element, false, isTwin));
    case NthLastOfType:
        return isParsed && selector.MatchesNth(1 + CountSiblings(element, true, isTwin));
    default: {
        const SelectorList* list = selector.Selectors();
        const auto counts = [&](const Element& sibling) { return !list || matchesAny(*list, sibling); };
        const bool isBackward = selector.PseudoClass() == NthLastChild;
        return counts(element) && (isParsed || !isBackward) && selector.MatchesNth(1 + CountSiblings(element, isBackward, counts));
    }
    }
}

bool Matcher::matchesAny(const SelectorList& list, const Element& element) const {
    for (const Selector* selector = list.First(); selector; selector = SelectorList::NextInList(selector)) {
        if (Match(*selector, element) == Outcome::Matches) return true;
    }
    return false;
}

bool Matcher::matchesHas(const Selector& relative, const Element& element) const {
    const Matcher inner(&element, depth);
    const auto matches = [&](const Element& candidate) { return inner.Match(relative, candidate) == Outcome::Matches; };
    const auto matchesBelow = [&](const Element& root) {
        for (const Node* node = Dom::NextInTree(root, &root); node; node = Dom::NextInTree(*node, &root)) {
            const auto* candidate = Dom::As<Element>(node);
            if (candidate && matches(*candidate)) return true;
        }
        return false;
    };
    const Place place = PlaceOf(relative);
    if (place == Place::Descendant) return matchesBelow(element);
    const bool isBeside = place == Place::Sibling || place == Place::DescendantOfSibling;
    for (const Element* candidate = isBeside ? Next(element) : Dom::FirstElementChild(element); candidate; candidate = Next(*candidate)) {
        if (place == Place::DescendantOfSibling ? matchesBelow(*candidate) : matches(*candidate)) return true;
    }
    return false;
}

}

bool Matches(const Selector& selector, const Element& element, const Node* scope) {
    return Matcher(scope, 0).Match(selector, element) == Outcome::Matches;
}

}
