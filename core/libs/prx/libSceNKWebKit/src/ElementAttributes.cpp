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

#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"

#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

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

}
