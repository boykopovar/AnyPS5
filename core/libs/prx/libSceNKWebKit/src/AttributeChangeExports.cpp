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
 *           (C) 2001 Peter Kelly (pmk@post.com)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008, 2009, 2013 Apple Inc. All rights reserved.
 *           (C) 2007 Eric Seidel (eric@webkit.org)
 *
 * Derived from Source/WebCore/dom/NamedNodeMap.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * Copyright (C) 2010 Google Inc. All rights reserved.
 * Copyright (C) 2015, 2016 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/DOMTokenList.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

#include "prx/libSceNKWebKit/include/AttributeChangeExports.hpp"

#include "prx/libSceNKWebKit/include/WtfAtomStringExports.hpp"
#include "prx/libSceNKWebKit/src/AttributeChange.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <cstdint>
#include <optional>

namespace {

using namespace NKWebKit;
using namespace NKWebKit::WebCoreAbi;
using Dom::Checked;
using Dom::FindSynchronizedAttribute;
using Markup::NodeName;
using WebCore::QualifiedName;
using WtfAbi::AtomString;
using WtfAbi::String;

constexpr unsigned MaxHtmlInteger = 0x7fffffff;

DomException ExceptionOf(Dom::ExceptionCode code) {
    return {static_cast<std::int32_t>(code), nullptr};
}

ExceptionOrVoid Returned(std::optional<Dom::ExceptionCode> error) {
    return error ? ExceptionOrVoid(ExceptionOf(*error)) : ExceptionOrVoid();
}

ExceptionOrNode Returned(Dom::AttributeNodeResult result) {
    ExceptionOrNode returned{};
    returned.hasValue = !result.error;
    if (result.error) returned.exception = ExceptionOf(*result.error);
    else returned.value = result.node.Leak();
    return returned;
}

Markup::Name CheckedName(const QualifiedName* name, const char* function) {
    return Markup::Name(&Checked(Checked(name, function).m_impl, function));
}

Attr& CheckedNode(Attr* node, const char* function) {
    Attr& attribute = Checked(node, function);
    if (attribute.element) Checked(attribute.element, function);
    return attribute;
}

Element& ElementOf(const NamedNodeMap* map, const char* function) {
    return Checked(Checked(map, function).element, function);
}

}

extern "C" {

ExceptionOrVoid APS5_VABI _ZN7WebCore7Element12setAttributeERKN3WTF10AtomStringES4_(Element* self, const AtomString* qualifiedName, const AtomString* value) {
    return Returned(Dom::SetAttribute(Checked(self, __func__), Checked(qualifiedName, __func__).string, Checked(value, __func__).string));
}

void APS5_VABI _ZN7WebCore7Element12setAttributeERKNS_13QualifiedNameERKN3WTF10AtomStringE(Element* self, const QualifiedName* name, const AtomString* value) {
    Dom::SetAttribute(Checked(self, __func__), CheckedName(name, __func__), Checked(value, __func__).string);
}

void APS5_VABI _ZN7WebCore7Element34setAttributeWithoutSynchronizationERKNS_13QualifiedNameERKN3WTF10AtomStringE(Element* self, const QualifiedName* name, const AtomString* value) {
    Dom::SetAttribute(Checked(self, __func__), CheckedName(name, __func__), Checked(value, __func__).string);
}

ExceptionOrVoid APS5_VABI _ZN7WebCore7Element14setAttributeNSERKN3WTF10AtomStringES4_S4_(Element* self, const AtomString* namespaceURI, const AtomString* qualifiedName, const AtomString* value) {
    return Returned(Dom::SetAttribute(Checked(self, __func__), Checked(namespaceURI, __func__).string, Checked(qualifiedName, __func__).string, Checked(value, __func__).string));
}

void APS5_VABI _ZN7WebCore7Element19setBooleanAttributeERKNS_13QualifiedNameEb(Element* self, const QualifiedName* name, bool value) {
    Dom::SetAttribute(Checked(self, __func__), CheckedName(name, __func__), value ? Dom::EmptyAtom().string : String());
}

void APS5_VABI _ZN7WebCore7Element20setIntegralAttributeERKNS_13QualifiedNameEi(Element* self, const QualifiedName* name, int value) {
    Dom::SetAttribute(Checked(self, __func__), CheckedName(name, __func__), _ZN3WTF10AtomString6numberEi(value).string);
}

void APS5_VABI _ZN7WebCore7Element28setUnsignedIntegralAttributeERKNS_13QualifiedNameEj(Element* self, const QualifiedName* name, unsigned value) {
    Dom::SetAttribute(Checked(self, __func__), CheckedName(name, __func__), _ZN3WTF10AtomString6numberEj(value <= MaxHtmlInteger ? value : 0).string);
}

void APS5_VABI _ZN7WebCore7Element22setTabIndexForBindingsEi(Element* self, int value) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::tabindexAttr, _ZN3WTF10AtomString6numberEi(value).string);
}

void APS5_VABI _ZN7WebCore7Element9setPseudoERKN3WTF10AtomStringE(Element* self, const AtomString* value) {
    Dom::SetAttribute(Checked(self, __func__), NodeName::pseudoAttr, Checked(value, __func__).string);
}

bool APS5_VABI _ZN7WebCore7Element15removeAttributeERKN3WTF10AtomStringE(Element* self, const AtomString* qualifiedName) {
    Element& element = Checked(self, __func__);
    return Dom::RemoveAttribute(element, FindSynchronizedAttribute(element, Checked(qualifiedName, __func__).string));
}

bool APS5_VABI _ZN7WebCore7Element17removeAttributeNSERKN3WTF10AtomStringES4_(Element* self, const AtomString* namespaceURI, const AtomString* localName) {
    Element& element = Checked(self, __func__);
    return Dom::RemoveAttribute(element, FindSynchronizedAttribute(element, Checked(namespaceURI, __func__).string, Checked(localName, __func__).string));
}

ExceptionOrNode APS5_VABI _ZN7WebCore7Element16setAttributeNodeERNS_4AttrE(Element* self, Attr* node) {
    return Returned(Dom::SetAttributeNode(Checked(self, __func__), CheckedNode(node, __func__)));
}

ExceptionOrNode APS5_VABI _ZN7WebCore7Element18setAttributeNodeNSERNS_4AttrE(Element* self, Attr* node) {
    return Returned(Dom::SetNamespacedAttributeNode(Checked(self, __func__), CheckedNode(node, __func__)));
}

ExceptionOrNode APS5_VABI _ZN7WebCore7Element19removeAttributeNodeERNS_4AttrE(Element* self, Attr* node) {
    return Returned(Dom::RemoveAttributeNode(Checked(self, __func__), CheckedNode(node, __func__)));
}

void APS5_VABI _ZN7WebCore4Attr8setValueERKN3WTF10AtomStringE(Attr* self, const AtomString* value) {
    Dom::SetValue(CheckedNode(self, __func__), Checked(value, __func__).string);
}

ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap12setNamedItemERNS_4AttrE(NamedNodeMap* self, Attr* node) {
    return Returned(Dom::SetAttributeNode(ElementOf(self, __func__), CheckedNode(node, __func__)));
}

ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap15removeNamedItemERKN3WTF10AtomStringE(NamedNodeMap* self, const AtomString* qualifiedName) {
    Element& element = ElementOf(self, __func__);
    return Returned(Dom::DetachAttribute(element, FindSynchronizedAttribute(element, Checked(qualifiedName, __func__).string)));
}

ExceptionOrNode APS5_VABI _ZN7WebCore12NamedNodeMap17removeNamedItemNSERKN3WTF10AtomStringES4_(NamedNodeMap* self, const AtomString* namespaceURI, const AtomString* localName) {
    Element& element = ElementOf(self, __func__);
    return Returned(Dom::DetachAttribute(element, FindSynchronizedAttribute(element, Checked(namespaceURI, __func__).string, Checked(localName, __func__).string)));
}

void APS5_VABI _ZN7WebCore12DOMTokenList8setValueERKN3WTF6StringE(DOMTokenList* self, const String* value) {
    const DOMTokenList& list = Checked(self, __func__);
    Dom::SetAttribute(Checked(list.element, __func__), CheckedName(list.attributeName, __func__), WtfAbi::AtomFrom(Checked(value, __func__)));
}

}
