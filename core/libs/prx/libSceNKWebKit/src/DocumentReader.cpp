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
    auto text = element ? Dom::UnitsOf(Dom::TextContent(*element, false).impl) : std::u16string();
    if (text.empty()) return std::nullopt;
    return text;
}

Dom::Ref<Dom::Document> CreateDocumentOf(const DocumentSource& source, const DocumentSettings& settings, WebCoreAbi::Settings* pageSettings, const std::string& caller, const std::shared_ptr<UncheckedElements>& unchecked, const std::shared_ptr<std::vector<Dom::Ref<Dom::Element>>>& placed) {
    const Dom::LoadedPage page{WtfAbi::MakeString(source.mimeType), {}, settings.origin, settings.isHttpEquivEnabled, settings.secureSchemes,
        source.contentLanguage.empty() ? WtfAbi::String() : WtfAbi::MakeString(source.contentLanguage), WtfAbi::MakeString(source.policy), WtfAbi::MakeString(source.reportOnlyPolicy), settings.policyBypassingSchemes, source.lastModified};
    if (!source.isMarkup) return Html::CreateTextDocument({true, false, caller, page, pageSettings}, source.url);
    const std::weak_ptr<UncheckedElements> known = unchecked;
    const auto willRemoveBody = [settings, caller, known](const Dom::Document& document) {
        if (const auto elements = known.lock()) CheckDocument(document, *elements, settings, caller);
    };
    const auto didPlaceElement = [known, placedElements = std::weak_ptr(placed)](Dom::Element& element) {
        if (const auto elements = known.lock()) elements->elements.emplace_back(&element);
        if (const auto elements = placedElements.lock()) elements->emplace_back(&element);
    };
    return Dom::CreateDocument(true, {true, settings.isScriptingEnabled, caller, page, pageSettings, willRemoveBody, didPlaceElement}, source.url);
}

}  // namespace

DocumentReader::DocumentReader(const DocumentSource& source, const DocumentSettings& settings, WebCoreAbi::Settings* pageSettings, std::string callerName)
    : settings(settings), caller(std::move(callerName)), decoder(source.encoding, settings.defaultEncoding, source.isMarkup), isMarkup(source.isMarkup),
      document(CreateDocumentOf(source, settings, pageSettings, caller, unchecked, placed)), parser(std::make_unique<Html::DocumentParser>(*document)) {
    document->bParsing = true;
    document->readyState = WebCoreAbi::ReadyStateLoading;
    Dom::SetPageEncoding(*document, KnownNameOf(KnownEncoding().decodedAs));
    parser->SetTitleObserver([this] { noteTitle(); });
}

DocumentFindings DocumentReader::Read(std::span<const std::uint8_t> bytes, bool isComplete) {
    const auto insecureContent = Dom::UnsupportedStateOf(*document).insecureContent;
    const bool hadDecided = decoder.HasDecided();
    const auto knownBefore = KnownEncoding().decodedAs;
    const auto text = decoder.Read(bytes, isComplete);
    if (hadDecided != decoder.HasDecided() || knownBefore != KnownEncoding().decodedAs) {
        if (isMarkup) RequireEncoding(KnownEncoding(), settings, caller);
        Dom::SetPageEncoding(*document, KnownNameOf(KnownEncoding().decodedAs));
    }
    if (!isMarkup && !text.empty()) parser->BeginPlainText();
    parser->Append(text);
    if (isComplete) parser->Finish();
    if (isMarkup) CheckDocument(*document, *unchecked, settings, caller);
    if (isComplete) {
        Stop();
        document->readyState = WebCoreAbi::ReadyStateComplete;
    }
    if (insecureContent == Dom::InsecureContent::None) findings.insecureContent = Dom::UnsupportedStateOf(*document).insecureContent;
    return std::exchange(findings, {});
}

void DocumentReader::Break() {
    parser.reset();
    *unchecked = {};
}

void DocumentReader::Stop() {
    Break();
    document->bParsing = false;
}

void DocumentReader::noteTitle() {
    auto title = TitleOf(*document);
    if (title == lastTitle) return;
    lastTitle = std::move(title);
    findings.titles.push_back(lastTitle ? DocumentTitle(WithCollapsedSpaces(*lastTitle)) : std::nullopt);
}

void RequireEncoding(const DocumentEncoding& encoding, const DocumentSettings& settings, const std::string& caller) {
    if (!encoding.isSupported) NotImplemented_nid_no_patch((caller + ": the encoding \"" + EncodeUtf8(encoding.name) + "\"").c_str());
    if (encoding.isDefault && settings.usesEncodingDetector) NotImplemented_nid_no_patch((caller + ": the encoding detector").c_str());
}

}  // namespace NKWebKit
