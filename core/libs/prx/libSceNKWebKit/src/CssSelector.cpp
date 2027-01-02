/*
 * Copyright (C) 1999-2003 Lars Knoll (knoll@kde.org)
 *               1999 Waldo Bastian (bastian@kde.org)
 *               2001 Andreas Schlapbach (schlpbch@iam.unibe.ch)
 *               2001-2003 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2002, 2006, 2007, 2008, 2009, 2010, 2013, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2008 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2010 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/css/CSSSelector.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2008, 2012, 2013, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/css/CSSSelectorList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2003 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2008, 2014 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/css/parser/CSSParserSelector.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/src/CssSelector.hpp"

#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <string_view>

namespace NKWebKit::Css {

namespace {

struct PseudoClassName {
    std::string_view name;
    PseudoClassType type;
};

struct PseudoElementName {
    std::string_view name;
    PseudoElementType type;
};

#define NKWEBKIT_CSS_PSEUDO_CLASS(identifier, name) {name, PseudoClassType::identifier},
#define NKWEBKIT_CSS_PSEUDO_ELEMENT(identifier, name) {name, PseudoElementType::identifier},

constexpr PseudoClassName PseudoClassNames[] = {NKWEBKIT_CSS_PSEUDO_CLASSES(NKWEBKIT_CSS_PSEUDO_CLASS)};
constexpr PseudoClassName PseudoClassAliases[] = {{"-khtml-drag", PseudoClassType::Drag}, {"-webkit-autofill", PseudoClassType::Autofill}};
constexpr PseudoElementName PseudoElementNames[] = {NKWEBKIT_CSS_PSEUDO_ELEMENTS(NKWEBKIT_CSS_PSEUDO_ELEMENT)};
constexpr PseudoElementName PseudoElementAliases[] = {
    {"file-selector-button", PseudoElementType::WebkitCustom},
    {"placeholder", PseudoElementType::WebkitCustom},
    {"-webkit-input-placeholder", PseudoElementType::WebkitCustomLegacyPrefixed},
    {"-webkit-file-upload-button", PseudoElementType::WebkitCustomLegacyPrefixed},
};
constexpr PseudoElementName PseudoElementsWithOneColon[] = {
    {"after", PseudoElementType::After},
    {"before", PseudoElementType::Before},
    {"first-letter", PseudoElementType::FirstLetter},
    {"first-line", PseudoElementType::FirstLine},
};

#undef NKWEBKIT_CSS_PSEUDO_CLASS
#undef NKWEBKIT_CSS_PSEUDO_ELEMENT

template <typename Names>
auto Find(const Names& names, const TextView& name, bool (*equals)(const TextView&, std::string_view) = EqualsIgnoringAsciiCase) {
    const auto found = std::ranges::find_if(names, [&](const auto& entry) { return !entry.name.empty() && equals(name, entry.name); });
    return found == std::end(names) ? decltype(names[0].type){} : found->type;
}

PseudoElementType FindExact(const auto& names, const TextView& name) {
    return Find(names, name, [](const TextView& left, std::string_view right) { return left == TextView(right); });
}

WtfAbi::String Share(WtfAbi::StringImpl* string) {
    if (string) string->refCount += 2;
    return WtfAbi::String(string);
}

WtfAbi::String LowercaseAtom(const TextView& name) { return WtfAbi::AtomLowercase(WtfAbi::AtomFrom(name.Units())); }

template <typename Shared>
void Release(Shared* shared) {
    if (!--shared->refCount) delete shared;
}

}

Selector::Selector(const Markup::Name& tag) : Selector(MatchType::Tag) {
    auto lowercase = WtfAbi::AtomLowercase(Share(tag.LocalName()));
    if (lowercase.impl == tag.LocalName()) {
        data.tag = Markup::Name(tag).Leak();
        return;
    }
    data.nameWithCase = new NameWithCase{1, tag, std::move(lowercase)};
    hasNameWithCase = true;
}

Selector::Selector(const Selector& other)
    : relation(other.relation), match(other.match), pseudoType(other.pseudoType), isLastInList(other.isLastInList),
      isLastInHistory(other.isLastInHistory), hasRareData(other.hasRareData),
      hasNameWithCase(other.hasNameWithCase), ignoresValueCase(other.ignoresValueCase),
      data(other.data) {
    if (hasRareData) ++data.rare->refCount;
    else if (hasNameWithCase) ++data.nameWithCase->refCount;
    else if (Match() == MatchType::Tag) ++data.tag->m_refCount;
    else if (data.value) data.value->refCount += 2;
}

Selector::Selector(Selector&& other) noexcept : Selector() { swap(other); }

Selector::~Selector() {
    if (hasRareData) Release(data.rare);
    else if (hasNameWithCase) Release(data.nameWithCase);
    else if (Match() == MatchType::Tag) Markup::Name::ReleaseImpl(data.tag);
    else WtfAbi::Release(data.value);
}

Selector& Selector::operator=(Selector other) noexcept {
    swap(other);
    return *this;
}

void Selector::swap(Selector& other) noexcept {
    std::byte bytes[sizeof(Selector)];
    std::memcpy(bytes, static_cast<const void*>(&other), sizeof(Selector));
    std::memcpy(static_cast<void*>(&other), static_cast<const void*>(this), sizeof(Selector));
    std::memcpy(static_cast<void*>(this), bytes, sizeof(Selector));
}

Selector::RareData& Selector::rareData() {
    if (!hasRareData) {
        auto* rare = new RareData;
        rare->value.impl = data.value;
        data.rare = rare;
        hasRareData = true;
    }
    return *data.rare;
}

const WebCore::QualifiedNameImpl& Selector::Tag() const { return hasNameWithCase ? *data.nameWithCase->originalName.Get() : *data.tag; }

WtfAbi::StringImpl* Selector::TagLowercaseLocalName() const { return hasNameWithCase ? data.nameWithCase->lowercaseLocalName.impl : data.tag->m_localName; }

bool Selector::MatchesNth(int count) const {
    const std::int64_t step = data.rare->nthStep;
    const std::int64_t distance = std::int64_t{count} - data.rare->nthOffset;
    if (!step) return !distance;
    return (step > 0 ? distance >= 0 : distance <= 0) && !(distance % step);
}

void Selector::SetValue(const WtfAbi::String& value, bool matchesLowercase) {
    auto stored = matchesLowercase ? WtfAbi::AtomLowercase(value) : value;
    std::swap(hasRareData ? data.rare->value.impl : data.value, stored.impl);
}

void Selector::SetAttribute(const Markup::Name& name, bool matchesLowercase, bool ignoresCase) {
    RareData& rare = rareData();
    rare.attribute = name;
    rare.attributeCanonicalLocalName = matchesLowercase ? WtfAbi::AtomLowercase(Share(name.LocalName())) : Share(name.LocalName());
    ignoresValueCase = ignoresCase;
}

void Selector::SetNth(int step, int offset) {
    rareData().nthStep = step;
    rareData().nthOffset = offset;
}

void Selector::SetArguments(const std::vector<WtfAbi::String>& arguments) {
    auto list = std::make_unique<WtfAbi::Vector<WtfAbi::String>>(static_cast<unsigned>(arguments.size()));
    for (const auto& argument : arguments) list->append(argument);
    rareData().argumentList = std::move(list);
}

void Selector::SetSelectors(SelectorList selectors) { rareData().selectorList = std::make_unique<SelectorList>(std::move(selectors)); }

SelectorList::SelectorList(std::vector<SelectorHistory> histories) {
    std::size_t size = 0;
    for (const auto& history : histories) size += history.size();
    if (!size) return;
    selectors = std::make_unique<Selector[]>(size);
    auto* next = selectors.get();
    for (auto& history : histories) {
        for (auto& selector : history) {
            *next = std::move(selector);
            next++->isLastInHistory = &selector == &history.back();
        }
    }
    next[-1].isLastInList = true;
}

SelectorList::SelectorList(const SelectorList& other) : selectors(other.IsEmpty() ? nullptr : std::make_unique<Selector[]>(other.count())) {
    std::copy_n(other.selectors.get(), other.count(), selectors.get());
}

const Selector* SelectorList::NextInList(const Selector* selector) {
    while (!selector->isLastInHistory) ++selector;
    return selector->isLastInList ? nullptr : selector + 1;
}

std::size_t SelectorList::count() const {
    if (IsEmpty()) return 0;
    const auto* last = First();
    while (!last->isLastInList) ++last;
    return static_cast<std::size_t>(last - First()) + 1;
}

PseudoElementType PseudoElementOf(const TextView& name, bool isHighlightEnabled) {
    auto type = FindExact(PseudoElementNames, name);
    if (type == PseudoElementType::Unknown) type = FindExact(PseudoElementAliases, name);
    if (type == PseudoElementType::Highlight && !isHighlightEnabled) return PseudoElementType::Unknown;
    if (type == PseudoElementType::Unknown && name.Part(0, 8) == TextView("-webkit-")) return PseudoElementType::WebkitCustom;
    return type;
}

Selector PseudoClassSelectorOf(const TextView& name) {
    auto type = Find(PseudoClassNames, name);
    if (type == PseudoClassType::Unknown) type = Find(PseudoClassAliases, name);
    if (type != PseudoClassType::Unknown) return Selector(type);
    const auto element = Find(PseudoElementsWithOneColon, name);
    if (element == PseudoElementType::Unknown) return Selector();
    Selector selector(element);
    selector.SetValue(LowercaseAtom(name));
    return selector;
}

Selector PseudoElementSelectorOf(const TextView& name, bool isHighlightEnabled) {
    const auto type = PseudoElementOf(name, isHighlightEnabled);
    if (type == PseudoElementType::Unknown) return Selector();
    Selector selector(type);
    if (type != PseudoElementType::WebkitCustomLegacyPrefixed) selector.SetValue(LowercaseAtom(name));
    else selector.SetValue(WtfAbi::AtomFrom(name == TextView("-webkit-input-placeholder") ? "placeholder" : "file-selector-button"));
    return selector;
}

}
