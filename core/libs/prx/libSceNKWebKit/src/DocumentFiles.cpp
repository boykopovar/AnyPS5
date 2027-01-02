// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/HTMLImageElement.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/html/HTMLLinkElement.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/LinkLoader.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/ReferrerPolicy.cpp
/*
 * Copyright (C) 1999 Lars Knoll (knoll@kde.org)
 *           (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Google Inc. All rights reserved.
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
 * Copyright (C) 2003-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2009 Rob Buis (rwlbuis@gmail.com)
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 * Copyright (C) 2011 Google Inc. All rights reserved.
 * Copyright (C) 2016-2017 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
/*
 * Copyright (C) 2018 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/DocumentFiles.hpp"

#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/ElementRareData.hpp"
#include "prx/libSceNKWebKit/src/LinkHeader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/SourceSet.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace NKWebKit {

namespace {

using Dom::Element;
using Dom::ElementName;
using Dom::NodeName;

constexpr std::u16string_view kOtherMedia[] = {u"aural", u"braille", u"embossed", u"handheld", u"print", u"projection", u"speech", u"tty", u"tv"};

std::u16string TextOf(const Element& element, NodeName attribute) {
    return Dom::UnitsOf(Dom::AttributeValue(element, attribute));
}

bool Has(const Element& element, NodeName attribute) {
    return Dom::AttributeValue(element, attribute) != nullptr;
}

MediaAnswer AnswerForMedium(std::u16string_view medium) {
    if (medium == u"all" || medium == u"screen") return MediaAnswer::Yes;
    return medium.empty() || IsOtherMedium(medium) ? MediaAnswer::No : MediaAnswer::Unknown;
}

std::optional<RequestReferrerPolicy> PolicyFromWord(std::u16string_view word) {
    if (word.empty() || !std::ranges::all_of(word, [](char16_t unit) { return unit == u'-' || (unit >= u'a' && unit <= u'z'); })) return std::nullopt;
    return RequestReferrerPolicyOf(std::string(word.begin(), word.end()));
}

std::optional<RequestReferrerPolicy> PolicyFromMeta(std::u16string_view content) {
    const auto word = Lowered(content);
    if (word == u"never") return RequestReferrerPolicy::NoReferrer;
    if (word == u"always") return RequestReferrerPolicy::UnsafeUrl;
    if (word == u"default") return RequestReferrerPolicy::NoReferrerWhenDowngrade;
    return PolicyFromWord(word);
}

CrossOriginMode ModeOf(bool isCrossOrigin, std::u16string_view value) {
    if (!isCrossOrigin) return CrossOriginMode::None;
    return Lowered(value) == u"use-credentials" ? CrossOriginMode::UseCredentials : CrossOriginMode::Anonymous;
}

bool IsImageType(std::u16string_view mimeType) {
    const auto type = WtfAbi::MakeString(mimeType);
    return _ZN7WebCore16MIMETypeRegistry34isSupportedImageVideoOrSVGMIMETypeERKN3WTF6StringE(type);
}

std::optional<FileKind> KindOfPreload(std::u16string_view destination, const std::string& caller) {
    const auto name = ProgramWebKitVersion() == WebKitVersion::V616 ? std::u16string(destination) : Lowered(destination);
    if (name == u"image") return FileKind::Image;
    if (name == u"style") return FileKind::Sheet;
    if (name == u"font" || name == u"script" || name == u"track" || Lowered(name) == u"fetch")
        NotImplemented_nid_no_patch((caller + " with a preload of the kind " + EncodeUtf8(name)).c_str());
    return std::nullopt;
}

bool IsPreloadTypeSupported(FileKind kind, std::u16string_view mimeType) {
    return mimeType.empty() || (kind == FileKind::Image ? IsImageType(mimeType) : Lowered(mimeType) == u"text/css");
}

const WtfAbi::StringImpl* SvgAddressOf(const Element& image) {
    const auto* address = Dom::AttributeValue(image, NodeName::hrefAttr);
    return address ? address : Dom::AttributeValue(image, NodeName::XLink_hrefAttr);
}

std::pair<bool, bool> SheetWordsOf(std::u16string relation) {
    std::ranges::replace(relation, u'\n', u' ');
    const auto words = u' ' + relation + u' ';
    return {words.find(u" stylesheet ") != std::u16string::npos, words.find(u" alternate ") != std::u16string::npos};
}

bool IsSheetType(const Element& link) {
    if (!Has(link, NodeName::typeAttr)) return true;
    const auto type = Lowered(TextOf(link, NodeName::typeAttr));
    return Trimmed(std::u16string_view(type).substr(0, type.find(u';'))) == u"text/css";
}

}  // namespace

MediaAnswer AnswerForMedia(std::u16string_view media) {
    const auto lowered = Lowered(media);
    if (Trimmed(std::u16string_view(lowered)).empty()) return MediaAnswer::Yes;
    auto result = MediaAnswer::No;
    for (std::size_t start = 0; start <= lowered.size();) {
        const auto end = std::min(lowered.find(u',', start), lowered.size());
        const auto answer = AnswerForMedium(Trimmed(std::u16string_view(lowered).substr(start, end - start)));
        if (answer == MediaAnswer::Yes) return answer;
        if (answer == MediaAnswer::Unknown) result = answer;
        start = end + 1;
    }
    return result;
}

bool IsOtherMedium(std::u16string_view medium) {
    return std::ranges::find(kOtherMedia, medium) != std::end(kOtherMedia);
}

std::vector<DocumentFile> DocumentFiles::ReadHeaders(Dom::Document& document, std::string_view referrerPolicies, std::u16string_view links) {
    if (const auto policy = RequestReferrerPolicyOf(referrerPolicies)) referrerPolicy = *policy;
    const auto& policy = Dom::PolicyOf(document);
    upgrades = policy.upgradesRequests && !policy.upgradingMeta;
    std::vector<DocumentFile> files;
    for (const auto& link : ReadLinkHeader(links)) {
        if (Lowered(link.relation) != u"preload") continue;
        const auto kind = KindOfPreload(link.destination, caller);
        if (!kind || !IsPreloadTypeSupported(*kind, link.mimeType) || !matchesMedia(link.media, "a preload")) continue;
        DocumentFile file{*kind, Dom::CompleteFallbackUrl(document, WtfAbi::MakeString(link.address), false)};
        if (_ZN3WTF31equalIgnoringFragmentIdentifierERKNS_3URLES2_(&file.url, &document.url)) continue;
        file.crossOrigin = ModeOf(link.isCrossOrigin, link.crossOrigin);
        file.referrerPolicy = PolicyFromWord(Lowered(link.referrerPolicy)).value_or(referrerPolicy);
        file.nonce = link.nonce;
        file.isPreload = true;
        file.isUpgraded = upgrades;
        files.push_back(std::move(file));
    }
    return files;
}

std::vector<DocumentFile> DocumentFiles::FindNew(std::vector<Dom::Ref<Element>> placed) {
    auto elements = std::exchange(openStyles, {});
    std::ranges::move(placed, std::back_inserter(elements));
    for (auto& element : elements) {
        if (!Dom::HasFlag(*element, WebCoreAbi::NodeFlagIsConnected)) continue;
        const bool isStyle = Dom::HasElementName(*element, ElementName::HTML_style) || Dom::HasElementName(*element, ElementName::SVG_style);
        if (isStyle && !Dom::HasFlag(*element, WebCoreAbi::NodeFlagIsParsingChildrenFinished)) {
            openStyles.push_back(std::move(element));
            continue;
        }
        const bool isNew = knownElements.insert(element.Get()).second;
        const bool mayBeMerged = Dom::HasElementName(*element, ElementName::HTML_html) || Dom::HasElementName(*element, ElementName::HTML_body);
        if (!isNew && !mayBeMerged) continue;
        readStyleAttribute(*element);
        readElement(*element);
    }
    return std::exchange(found, {});
}

void DocumentFiles::readElement(const Element& element) {
    switch (Dom::ElementNameOf(element)) {
    case ElementName::HTML_base:
        hasBase = hasBase || Has(element, NodeName::hrefAttr);
        return;
    case ElementName::HTML_meta:
        return readMeta(element);
    case ElementName::HTML_img:
        return readImage(element);
    case ElementName::HTML_link:
        return readLink(element);
    case ElementName::HTML_style:
    case ElementName::SVG_style:
        return readStyle(element);
    case ElementName::HTML_input:
        if (Lowered(TextOf(element, NodeName::typeAttr)) == u"image") addImage(element, TextOf(element, NodeName::srcAttr));
        return;
    case ElementName::SVG_image:
        return addImage(element, Dom::UnitsOf(SvgAddressOf(element)));
    case ElementName::HTML_body:
    case ElementName::HTML_table:
    case ElementName::HTML_colgroup:
    case ElementName::HTML_col:
    case ElementName::HTML_thead:
    case ElementName::HTML_tbody:
    case ElementName::HTML_tfoot:
    case ElementName::HTML_tr:
    case ElementName::HTML_td:
    case ElementName::HTML_th:
        return addImage(element, TextOf(element, NodeName::backgroundAttr));
    default:
        return;
    }
}

void DocumentFiles::readMeta(const Element& meta) {
    if (Dom::PolicyOf(Dom::DocumentOf(meta)).upgradingMeta == &meta) upgrades = true;
    if (!Has(meta, NodeName::contentAttr) || Lowered(TextOf(meta, NodeName::nameAttr)) != u"referrer") return;
    if (const auto policy = PolicyFromMeta(TextOf(meta, NodeName::contentAttr))) referrerPolicy = *policy;
}

void DocumentFiles::readImage(const Element& image) {
    const bool mayBeLazy = ProgramWebKitVersion() != WebKitVersion::V610 && Dom::ParserEnvironmentOf(Dom::DocumentOf(image)).isScriptingEnabled;
    if (mayBeLazy && Lowered(TextOf(image, NodeName::loadingAttr)) == u"lazy") return;
    const auto fromPicture = addressFromPicture(image);
    const auto address = fromPicture ? *fromPicture : chooseImage(TextOf(image, NodeName::srcsetAttr), TextOf(image, NodeName::srcAttr));
    addImage(image, address.empty() ? TextOf(image, NodeName::srcAttr) : address);
}

void DocumentFiles::readLink(const Element& link) {
    const auto relation = Lowered(TextOf(link, NodeName::relAttr));
    if (relation == u"preload") return readPreload(link);
    const auto [isSheet, isAlternate] = SheetWordsOf(relation);
    if (!isSheet || Has(link, NodeName::disabledAttr) || !IsSheetType(link)) return;
    DocumentFile file{FileKind::Sheet};
    file.charset = TextOf(link, NodeName::charsetAttr);
    file.integrity = TextOf(link, NodeName::integrityAttr);
    file.isInactive = isAlternate || AnswerForMedia(TextOf(link, NodeName::mediaAttr)) == MediaAnswer::No;
    file.isAlternate = isAlternate;
    addLink(link, std::move(file));
}

void DocumentFiles::readPreload(const Element& link) {
    const auto kind = KindOfPreload(TextOf(link, NodeName::asAttr), caller);
    if (!kind || !IsPreloadTypeSupported(*kind, TextOf(link, NodeName::typeAttr)) || !matchesMedia(TextOf(link, NodeName::mediaAttr), "a preload")) return;
    DocumentFile file{*kind};
    file.isPreload = true;
    addLink(link, std::move(file));
}

void DocumentFiles::readStyle(const Element& style) {
    if (Dom::IsStyleRefused(style, Dom::StyleSource::Element)) return;
    const auto type = TextOf(style, NodeName::typeAttr);
    const bool isHtml = Dom::NamespaceOf(style) == Dom::Namespace::HTML;
    if (!type.empty() && (isHtml ? Lowered(type) : type) != u"text/css") return;
    DocumentFile file{FileKind::StyleText};
    file.url = complete(style, u"");
    file.owner = Dom::Ref(const_cast<Dom::Element*>(&style));
    file.text = Dom::UnitsOf(Dom::TextContent(style, false).impl);
    file.isUpgraded = upgrades;
    found.push_back(std::move(file));
}

void DocumentFiles::readStyleAttribute(const Element& element) {
    const auto declarations = TextOf(element, NodeName::styleAttr);
    if (declarations.find(u'(') == std::u16string::npos || Dom::IsStyleRefused(element, Dom::StyleSource::Attribute)) return;
    DocumentFile file{FileKind::StyleText, complete(element, u"")};
    file.text = u"*{" + declarations + u"}";
    found.push_back(std::move(file));
}

void DocumentFiles::addImage(const Element& element, std::u16string_view address) {
    if (Trimmed(address).empty()) return;
    DocumentFile file{FileKind::Image, complete(element, address)};
    add(element, std::move(file));
}

void DocumentFiles::addLink(const Element& link, DocumentFile file) {
    const auto address = TextOf(link, NodeName::hrefAttr);
    if (Trimmed(address).empty() || Dom::IsStyleRefused(link, Dom::StyleSource::Element)) return;
    file.url = complete(link, address);
    file.nonce = Dom::NonceForLink(link);
    add(link, std::move(file));
}

void DocumentFiles::add(const Element& element, DocumentFile file) {
    const auto name = Dom::ElementNameOf(element);
    file.owner = Dom::Ref(const_cast<Dom::Element*>(&element));
    const bool hasPolicy = name == ElementName::HTML_link || name == ElementName::HTML_img;
    const auto ownPolicy = hasPolicy ? PolicyFromWord(Lowered(TextOf(element, NodeName::referrerpolicyAttr))) : std::nullopt;
    file.referrerPolicy = ownPolicy.value_or(referrerPolicy);
    file.isDecided = name == ElementName::HTML_link;
    file.crossOrigin = ModeOf(Has(element, NodeName::crossoriginAttr), TextOf(element, NodeName::crossoriginAttr));
    file.isUpgraded = upgrades;
    found.push_back(std::move(file));
}

bool DocumentFiles::matchesMedia(std::u16string_view media, const char* subject) const {
    const auto answer = AnswerForMedia(media);
    if (answer == MediaAnswer::Unknown) NotImplemented_nid_no_patch((caller + " with " + subject + " for the media \"" + EncodeUtf8(media) + "\"").c_str());
    return answer == MediaAnswer::Yes;
}

WebCoreAbi::OwnedUrl DocumentFiles::complete(const Element& element, std::u16string_view address) const {
    const auto& document = Dom::DocumentOf(element);
    const auto text = WtfAbi::MakeString(Trimmed(address));
    const bool isSvg = Dom::HasElementName(element, ElementName::SVG_image);
    return hasBase ? Dom::CompleteUrl(document, text, isSvg) : Dom::CompleteFallbackUrl(document, text, isSvg);
}

std::optional<std::u16string> DocumentFiles::addressFromPicture(const Element& image) {
    const auto* picture = Dom::ParentElement(image);
    if (!picture || !Dom::HasElementName(*picture, ElementName::HTML_picture)) return std::nullopt;
    const bool continuesPicture = imageInPicture && Dom::ParentElement(*imageInPicture) == picture;
    if (!continuesPicture) pictureAddress = std::nullopt;
    const auto* source = continuesPicture ? Dom::NextElementSibling(*imageInPicture) : Dom::FirstElementChild(*picture);
    imageInPicture = &image;
    for (; source && source != &image && !pictureAddress; source = Dom::NextElementSibling(*source)) {
        const auto sourceSet = TextOf(*source, NodeName::srcsetAttr);
        if (!Dom::HasElementName(*source, ElementName::HTML_source) || sourceSet.empty()) continue;
        const auto type = TextOf(*source, NodeName::typeAttr);
        const auto mimeType = Trimmed(std::u16string_view(type).substr(0, type.find(u';')));
        if (!mimeType.empty() && !IsImageType(mimeType)) continue;
        if (!matchesMedia(TextOf(*source, NodeName::mediaAttr), "a picture source")) continue;
        if (auto address = chooseImage(sourceSet, {}); !address.empty()) pictureAddress = std::move(address);
    }
    return pictureAddress;
}

std::u16string DocumentFiles::chooseImage(std::u16string_view sourceSet, std::u16string_view source) const {
    auto chosen = ChooseImage(sourceSet, source, deviceScale);
    if (chosen.dependsOnPageWidth) NotImplemented_nid_no_patch((caller + " with a srcset that depends on the width of the page").c_str());
    return std::move(chosen.address);
}

}  // namespace NKWebKit
