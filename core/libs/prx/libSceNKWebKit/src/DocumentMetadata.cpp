/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 *           (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008, 2009, 2011, 2012 Google Inc. All rights reserved.
 * Copyright (C) 2010 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) Research In Motion Limited 2010-2011. All rights reserved.
 *
 * Derived from Source/WebCore/dom/Document.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLMetaElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *           (C) 2001 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2008, 2009, 2010 Apple Inc. All rights reserved.
 *
 * Derived from Source/WebCore/html/HTMLBaseElement.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 *  Copyright (C) 2000 Harri Porten (porten@kde.org)
 *  Copyright (C) 2006 Jon Shier (jshier@iastate.edu)
 *  Copyright (C) 2003, 2004, 2005, 2006, 2007, 2010 Apple Inc. All rights reseved.
 *  Copyright (C) 2006 Alexey Proskuryakov (ap@webkit.org)
 *
 * Derived from Source/WebCore/page/WindowFeatures.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Lesser General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301
 *  USA
 */

#include "prx/libSceNKWebKit/src/DocumentMetadata.hpp"

#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/WebCoreViewport.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

constexpr std::u16string_view HtmlSpaces = u" \t\n\f\r";
constexpr std::u16string_view ViewportSeparators = u" \t\n\r=,";
constexpr std::u16string_view ViewportSeparatorsBeforeValue = u" \t\n\r=";

std::u16string TextOf(const StringImpl* string) {
    const auto view = WtfAbi::ViewOf(string);
    std::u16string text;
    for (unsigned index = 0; index < view.length; ++index) text += WtfAbi::CodeUnitAt(view, index);
    return text;
}

String StripHtmlSpaces(const StringImpl* string) {
    const std::u16string text = TextOf(string);
    const std::size_t start = text.find_first_not_of(HtmlSpaces);
    if (start == std::u16string::npos) return String();
    return WtfAbi::MakeString(text.substr(start, text.find_last_not_of(HtmlSpaces) + 1 - start));
}

WtfAbi::StringView ViewOf(std::u16string_view text) {
    return {text.data(), static_cast<unsigned>(text.size()), false};
}

void ProcessViewport(Document& document, const StringImpl& features) {
    if (WebCore::ViewportArguments613::ViewportMeta < document.viewportArguments.type) return;
    RequireNoFrame(document, "WebCore::Chrome::dispatchViewportPropertiesDidChange");
    WebCore::ViewportArguments613 arguments;
    arguments.type = WebCore::ViewportArguments613::ViewportMeta;

    const std::u16string storage = TextOf(&features);
    const std::u16string_view text = storage;
    const auto end = [&](std::size_t found) { return std::min(found, text.size()); };
    for (std::size_t position = 0; position < text.size();) {
        const std::size_t keyStart = end(text.find_first_not_of(ViewportSeparators, position));
        const std::size_t keyEnd = end(text.find_first_of(ViewportSeparators, keyStart));
        const std::size_t equalsSign = end(text.find_first_of(u"=,", keyEnd));
        const std::size_t valueStart = end(text.find_first_not_of(ViewportSeparatorsBeforeValue, equalsSign));
        position = end(text.find_first_of(ViewportSeparators, valueStart));
        WebCore::SetDocumentViewportFeature(arguments, ViewOf(text.substr(keyStart, keyEnd - keyStart)), ViewOf(text.substr(valueStart, position - valueStart)));
    }
    document.viewportArguments = arguments;
}

bool IsDescendantOf(const Node& node, const Node* ancestor) {
    const Node* parent = node.parentNode;
    while (parent && parent != ancestor) parent = parent->parentNode;
    return parent != nullptr;
}

}

void ProcessBaseElement(Document& document) {
    StringImpl* href = nullptr;
    StringImpl* target = nullptr;
    for (const Node* node = &document; node && !(href && target); node = NextInTree(*node, &document)) {
        if (!HasElementName(*node, ElementName::HTML_base)) continue;
        const auto& base = static_cast<const Element&>(*node);
        if (!href) href = AttributeValue(base, NodeName::hrefAttr);
        if (!target) target = AttributeValue(base, NodeName::targetAttr);
    }
    if (target) target->refCount += 2;
    document.baseTarget = String(target);
    SetBaseElementUrl(document, StripHtmlSpaces(href));
}

void ProcessMetaElement(const Element& meta) {
    StringImpl* content = AttributeValue(meta, NodeName::contentAttr);
    if (!content) return;
    Document& document = DocumentOf(meta);
    if (WtfAbi::EqualsLettersIgnoringAsciiCase(AttributeValue(meta, NodeName::nameAttr), "viewport")) ProcessViewport(document, *content);
    const LoadedPage* page = LoadedPageOf(document);
    if (page && !page->isHttpEquivEnabled) return;
    const StringImpl* header = AttributeValue(meta, NodeName::http_equivAttr);
    if (WtfAbi::EqualsIgnoringAsciiCase(header, "content-language")) {
        content->refCount += 2;
        document.contentLanguage = String(content);
    }
    const bool isPolicy = WtfAbi::EqualsIgnoringAsciiCase(header, "content-security-policy");
    if (isPolicy && IsDescendantOf(meta, HeadOf(document))) UnsupportedStateOf(document).hasContentSecurityPolicy = true;
}

void MetadataElementInserted(const Element& element) {
    if (HasElementName(element, ElementName::HTML_base)) ProcessBaseElement(DocumentOf(element));
    else if (HasElementName(element, ElementName::HTML_meta)) ProcessMetaElement(element);
}

void MetadataAttributeChanged(const Element& element, const Attribute& attribute) {
    if (!HasFlag(element, NodeFlagIsConnected)) return;
    const auto isNamed = [&](NodeName name) { return HasExactName(attribute, name); };
    if (HasElementName(element, ElementName::HTML_base)) {
        if (isNamed(NodeName::hrefAttr) || isNamed(NodeName::targetAttr)) ProcessBaseElement(DocumentOf(element));
    } else if (HasElementName(element, ElementName::HTML_meta)) {
        if (isNamed(NodeName::contentAttr) || isNamed(NodeName::http_equivAttr) || isNamed(NodeName::mediaAttr) || isNamed(NodeName::nameAttr)) ProcessMetaElement(element);
    }
}

void MetadataElementRemoved(const Element& element, Document& document) {
    if (HasElementName(element, ElementName::HTML_base)) ProcessBaseElement(document);
}

}
