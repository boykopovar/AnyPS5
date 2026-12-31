// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Document.cpp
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

#include "prx/libSceNKWebKit/src/DocumentReader.hpp"

#include "prx/libSceNKWebKit/src/HtmlDocumentParser.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libc/include/General.hpp"

#include <utility>

namespace NKWebKit {

namespace {

const Dom::Element* TitleElementOf(const Dom::Document& document) {
    for (const Dom::Node* node = document.firstChild; node; node = Dom::NextInTree(*node, nullptr))
        if (Dom::HasElementName(*node, Dom::ElementName::HTML_title)) return static_cast<const Dom::Element*>(node);
    return nullptr;
}

bool IsInBody(const Dom::Node& node) {
    for (const Dom::Node* parent = node.parentNode; parent; parent = parent->parentNode)
        if (Dom::HasElementName(*parent, Dom::ElementName::HTML_body)) return true;
    return false;
}

std::u16string WithCollapsedSpaces(const std::u16string& text) {
    std::u16string result;
    bool space = false;
    for (const auto character : text) {
        if (character == u' ' || (character >= u'\t' && character <= u'\r' && character != u'\v')) {
            space = true;
            continue;
        }
        if (std::exchange(space, false) && !result.empty()) result.push_back(u' ');
        result.push_back(character);
    }
    return result;
}

std::optional<std::u16string> TitleOf(const Dom::Document& document) {
    const auto* element = TitleElementOf(document);
    const auto text = element ? Dom::UnitsOf(Dom::TextContent(*element, false).impl) : std::u16string();
    if (text.empty()) return std::nullopt;
    return WithCollapsedSpaces(text);
}

}  // namespace

LoadedDocument ReadDocument(const DocumentSource& source, const DocumentSettings& settings, WebCoreAbi::Settings* pageSettings, const std::string& caller) {
    LoadedDocument result{DecodeDocument(source.bytes, source.encoding, settings.defaultEncoding, source.isMarkup), nullptr, std::nullopt};
    result.readLength = source.bytes.size();
    if (!result.decoded.text) return result;
    const Dom::LoadedPage page{WtfAbi::MakeString(source.mimeType), WtfAbi::MakeString(KnownNameOf(result.decoded.decodedAs)), settings.origin, settings.isHttpEquivEnabled, settings.secureSchemes,
        source.contentLanguage.empty() ? WtfAbi::String() : WtfAbi::MakeString(source.contentLanguage), WtfAbi::MakeString(source.policy), WtfAbi::MakeString(source.reportOnlyPolicy), settings.policyBypassingSchemes, source.lastModified};
    if (!source.isMarkup) {
        result.document = Html::ParseTextDocument(*result.decoded.text, {true, false, caller, page, pageSettings}, source.url);
        return result;
    }
    const auto check = [settings, caller](const Dom::Document& document) {
        CheckDocument(document, settings, caller);
        if (TitleOf(document) && IsInBody(*TitleElementOf(document))) NotImplemented_nid_no_patch((caller + ": a document with a title that a frameset removes").c_str());
    };
    result.document = Dom::CreateDocument(true, {true, settings.isScriptingEnabled, caller, page, pageSettings, check}, source.url);
    Html::DocumentParser parser(*result.document);
    parser.Append(*result.decoded.text);
    const auto* openText = parser.OpenTextElement();
    if (source.isComplete) parser.Finish();
    CheckDocument(*result.document, settings, caller);
    parser.Finish();
    result.title = TitleOf(*result.document);
    result.isTitleOpen = openText && openText == TitleElementOf(*result.document);
    result.insecureContent = Dom::UnsupportedStateOf(*result.document).insecureContent;
    return result;
}

void RequireEncoding(const DecodedDocument& decoded, const DocumentSettings& settings, const std::string& caller) {
    if (!decoded.text) NotImplemented_nid_no_patch((caller + ": the encoding \"" + EncodeUtf8(decoded.encoding) + "\"").c_str());
    if (decoded.usesDefaultEncoding && settings.usesEncodingDetector) NotImplemented_nid_no_patch((caller + ": the encoding detector").c_str());
}

}  // namespace NKWebKit
