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
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2009, 2010, 2012 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Attr.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010-2017 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/parser/HTMLParserIdioms.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <array>
#include <string_view>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

void SynchronizeStyleAttribute(const Element& element) {
    if (element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagStyleAttributeIsDirty)
        NotImplemented_nid_no_patch("WebCore::StyledElement::synchronizeStyleAttributeInternal");
}

void SynchronizeSvgAttributes(const Element& element) {
    if (element.elementData && element.elementData->arraySizeAndFlags & ElementDataFlagAnimatedSVGAttributesAreDirty)
        NotImplemented_nid_no_patch("WebCore::SVGElement::synchronizeAttribute");
}

const Attribute* FindLanguageAttribute(const Element& element) {
    const Attribute* language = nullptr;
    for (const Attribute& attribute : AttributesOf(element)) {
        if (!WtfAbi::EqualsLiteral(attribute.name->m_localName, "lang")) continue;
        if (Markup::FindNamespace(attribute.name->m_namespace) == Markup::Namespace::XML) return &attribute;
        if (!attribute.name->m_namespace) language = &attribute;
    }
    return language;
}

}

void SynchronizeAllAttributes(const Element& element) {
    SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
}

const Attribute* FindSynchronizedAttribute(const Element& element, const WebCore::QualifiedNameImpl& name) {
    if (&name == Markup::NameForNode(NodeName::styleAttr).Get()) SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
    return FindAttribute(element, name);
}

const Attribute* FindSynchronizedAttribute(const Element& element, const String& qualifiedName) {
    const bool isStyle = IgnoresAttributeCase(element) ? WtfAbi::EqualsLettersIgnoringAsciiCase(qualifiedName.impl, "style") : WtfAbi::EqualsLiteral(qualifiedName.impl, "style");
    if (isStyle) SynchronizeStyleAttribute(element);
    SynchronizeSvgAttributes(element);
    return FindAttribute(element, qualifiedName);
}

const Attribute* FindSynchronizedAttribute(const Element& element, const String& namespaceURI, const String& localName) {
    return element.elementData ? FindSynchronizedAttribute(element, *Name(String(), localName, namespaceURI).Get()) : nullptr;
}

const WtfAbi::AtomString& ValueOf(const Attribute* attribute) {
    return attribute ? AsAtom(attribute->value) : NullAtom();
}

const WtfAbi::AtomString& ValueOf(const Attr& attribute) {
    return attribute.element ? ValueOf(FindSynchronizedAttribute(*attribute.element, *attribute.name)) : AsAtom(attribute.standaloneValue);
}

const WtfAbi::AtomString& ValueOf(const Element& element, NodeName attributeName) {
    return ValueOf(FindAttribute(element, *Markup::NameForNode(attributeName).Get()));
}

bool HasAttribute(const Element& element, NodeName attributeName) {
    return FindAttribute(element, *Markup::NameForNode(attributeName).Get()) != nullptr;
}

String LanguageOf(const Element& element) {
    for (const Element* ancestor = &element; ancestor; ancestor = ParentElement(*ancestor)) {
        if (const Attribute* language = FindLanguageAttribute(*ancestor)) return ValueOf(language).string;
    }
    return WtfAbi::AtomFrom(DocumentOf(element).contentLanguage);
}

String CrossOriginOf(const Element& element) {
    const StringImpl* value = AttributeValue(element, NodeName::crossoriginAttr);
    if (!value) return String();
    return WtfAbi::MakeString(WtfAbi::EqualsIgnoringAsciiCase(value, "use-credentials") ? u"use-credentials" : u"anonymous");
}

struct Direction {
    explicit Direction(std::string_view text) : name(text), value{WtfAbi::AtomFrom(text)} {}

    std::string_view name;
    WtfAbi::AtomString value;
};

struct Directions {
    std::array<Direction, 3> values{Direction("ltr"), Direction("rtl"), Direction("auto")};
};

const WtfAbi::AtomString& ValidDirectionValue(const WtfAbi::StringImpl* value) {
    for (const Direction& direction : HostThreadLocal<Directions, Directions>().values) {
        if (WtfAbi::EqualsLettersIgnoringAsciiCase(value, direction.name)) return direction.value;
    }
    return NullAtom();
}

}
