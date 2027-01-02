/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2011 Motorola Mobility. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2007 David Smith (catfish.man@gmail.com)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 *           (C) 2007 Eric Seidel (eric@webkit.org)
 *
 * Derived from Source/WebCore/dom/Element.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2018 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/InputMode.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2019 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/EnterKeyHint.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/HtmlElementExports.hpp"

#include "prx/libSceNKWebKit/src/AttributeChange.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/HtmlFormOwner.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Markup::NodeName;
using WtfAbi::AtomString;
using WtfAbi::EqualLettersIgnoringASCIICase;
using WtfAbi::String;
using WtfAbi::StringImpl;
using WtfAbi::ViewOf;

constexpr const char* EditableStates[] = {"true", "false", "plaintext-only"};

template <typename TValue>
struct Keyword {
    std::string_view name;
    TValue value;
};

constexpr Keyword<InputMode> InputModes[] = {
    {"none", InputMode::None}, {"text", InputMode::Text}, {"tel", InputMode::Telephone}, {"url", InputMode::Url},
    {"email", InputMode::Email}, {"numeric", InputMode::Numeric}, {"decimal", InputMode::Decimal}, {"search", InputMode::Search},
};

constexpr Keyword<EnterKeyHint> EnterKeyHints[] = {
    {"enter", EnterKeyHint::Enter}, {"done", EnterKeyHint::Done}, {"go", EnterKeyHint::Go}, {"next", EnterKeyHint::Next},
    {"previous", EnterKeyHint::Previous}, {"search", EnterKeyHint::Search}, {"send", EnterKeyHint::Send},
};

template <typename TValue, std::size_t Size>
TValue ValueNamed(const Keyword<TValue> (&keywords)[Size], const StringImpl* name) {
    const auto found = std::ranges::find_if(keywords, [&](const Keyword<TValue>& keyword) { return WtfAbi::EqualsLettersIgnoringAsciiCase(name, keyword.name); });
    return found == std::end(keywords) ? TValue::Unspecified : found->value;
}

bool InheritedState(const Element& element, NodeName attributeName, bool onlyHtmlElements, std::string_view on, std::string_view off) {
    for (const Element* ancestor = &element; ancestor; ancestor = Dom::ParentElement(*ancestor)) {
        const StringImpl* value = Dom::AttributeValue(*ancestor, attributeName);
        if (!value || (onlyHtmlElements && !Dom::HasFlag(*ancestor, NodeFlagIsHTMLElement))) continue;
        if (!value->length || EqualLettersIgnoringASCIICase(ViewOf(value), on)) return true;
        if (EqualLettersIgnoringASCIICase(ViewOf(value), off)) return false;
    }
    return true;
}

}

extern "C" {

String APS5_VABI _ZNK7WebCore11HTMLElement5titleEv(const Element* self) {
    return Dom::ValueOf(Checked(self, __func__), NodeName::titleAttr).string;
}

const AtomString* APS5_VABI _ZNK7WebCore11HTMLElement3dirEv(const Element* self) {
    return &Dom::ValidDirectionValue(Dom::AttributeValue(Checked(self, __func__), NodeName::dirAttr));
}

bool APS5_VABI _ZNK7WebCore11HTMLElement9translateEv(const Element* self) {
    return InheritedState(Checked(self, __func__), NodeName::translateAttr, true, "yes", "no");
}

bool APS5_VABI _ZNK7WebCore11HTMLElement10spellcheckEv(const Element* self) {
    return InheritedState(Checked(self, __func__), NodeName::spellcheckAttr, false, "true", "false");
}

String APS5_VABI _ZNK7WebCore11HTMLElement15contentEditableEv(const Element* self) {
    const StringImpl* value = Dom::AttributeValue(Checked(self, __func__), NodeName::contenteditableAttr);
    if (!value) return WtfAbi::MakeString(u"inherit");
    if (!value->length || EqualLettersIgnoringASCIICase(ViewOf(value), "true")) return WtfAbi::MakeString(u"true");
    if (EqualLettersIgnoringASCIICase(ViewOf(value), "false")) return WtfAbi::MakeString(u"false");
    return WtfAbi::MakeString(EqualLettersIgnoringASCIICase(ViewOf(value), "plaintext-only") ? u"plaintext-only" : u"inherit");
}

InputMode APS5_VABI _ZNK7WebCore11HTMLElement18canonicalInputModeEv(const Element* self) {
    return ValueNamed(InputModes, Dom::AttributeValue(Checked(self, __func__), NodeName::inputmodeAttr));
}

EnterKeyHint APS5_VABI _ZNK7WebCore11HTMLElement21canonicalEnterKeyHintEv(const Element* self) {
    return ValueNamed(EnterKeyHints, Dom::AttributeValue(Checked(self, __func__), NodeName::enterkeyhintAttr));
}

void APS5_VABI _ZN7WebCore11HTMLElement6setDirERKN3WTF10AtomStringE(Element* self, const AtomString* value) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::dirAttr, Checked(value, __func__).string);
}

void APS5_VABI _ZN7WebCore11HTMLElement12setTranslateEb(Element* self, bool isTranslated) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::translateAttr, WtfAbi::AtomFrom(isTranslated ? "yes" : "no"));
}

void APS5_VABI _ZN7WebCore11HTMLElement13setSpellcheckEb(Element* self, bool isChecked) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::spellcheckAttr, WtfAbi::AtomFrom(isChecked ? "true" : "false"));
}

void APS5_VABI _ZN7WebCore11HTMLElement12setDraggableEb(Element* self, bool isDraggable) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::draggableAttr, WtfAbi::AtomFrom(isDraggable ? "true" : "false"));
}

ExceptionOrVoid APS5_VABI _ZN7WebCore11HTMLElement18setContentEditableERKN3WTF6StringE(Element* self, const String* state) {
    Element& element = Checked(self, __func__);
    const StringImpl* wanted = Checked(state, __func__).impl;
    const auto isWanted = [&](std::string_view name) { return WtfAbi::EqualsLettersIgnoringAsciiCase(wanted, name); };
    const auto found = std::ranges::find_if(EditableStates, isWanted);
    if (found == std::end(EditableStates) && !isWanted("inherit")) return ExceptionOrVoid(DomException{static_cast<std::int32_t>(Dom::ExceptionCode::Syntax), nullptr});
    Dom::SetAttribute(element, NodeName::contenteditableAttr, found == std::end(EditableStates) ? String() : WtfAbi::AtomFrom(*found));
    return ExceptionOrVoid();
}

Element* APS5_VABI _ZNK7WebCore11HTMLElement4formEv(const Element* self) {
    return Dom::ClosestForm(Checked(self, __func__));
}

}
