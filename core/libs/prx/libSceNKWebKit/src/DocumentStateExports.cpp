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

#include "prx/libSceNKWebKit/include/DocumentStateExports.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"

#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/AttributeChange.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/DomExportSupport.hpp"
#include "prx/libSceNKWebKit/src/ElementAttributes.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>

namespace {

using namespace NKWebKit::WebCoreAbi;
namespace Dom = NKWebKit::Dom;
namespace WtfAbi = NKWebKit::WtfAbi;
using Dom::Checked;
using Dom::RequireNoFrame;
using Dom::RequireNoPage;
using WtfAbi::AtomString;
using WtfAbi::String;

constexpr std::int32_t NotSupportedError = 6;

const Document& CheckedDocument(const Document* self, const char* function) {
    return Dom::RequireDocument(Checked(self, function));
}

Document& CheckedDocument(Document* self, const char* function) {
    return Dom::RequireDocument(Checked(self, function));
}

std::size_t StyleRecalcCountOffset() {
    switch (NKWebKit::ProgramWebKitVersion()) {
    case NKWebKit::WebKitVersion::V610:
        return 0x7fc;
    case NKWebKit::WebKitVersion::V616:
        return 0xae0;
    default:
        return offsetof(Document, styleRecalcCount);
    }
}

void SetBodyAttribute(Document* self, Dom::NodeName attributeName, const String* value, const char* function) {
    Element* body = Dom::BodyOf(CheckedDocument(self, function));
    const String& newValue = Checked(value, function);
    if (body) Dom::SetAttribute(*body, attributeName, WtfAbi::AtomFrom(newValue));
}

const AtomString& BodyAttribute(const Document* self, Dom::NodeName attributeName, const char* function) {
    const Element* body = Dom::BodyOf(CheckedDocument(self, function));
    if (!body) return Dom::EmptyAtom();
    for (const Attribute& attribute : Dom::AttributesOf(*body)) {
        if (Dom::IsAttributeNamed(attribute, attributeName)) return Dom::AsAtom(attribute.value);
    }
    return Dom::NullAtom();
}

String SuggestedMimeType(const Document& document) {
    if (document.documentClasses & DocumentClassXHTML) return WtfAbi::MakeString(u"application/xhtml+xml");
    if (document.documentClasses & DocumentClassSVG) return WtfAbi::MakeString(u"image/svg+xml");
    if (document.xmlStandalone == XmlStandalone::Standalone) return WtfAbi::MakeString(u"text/xml");
    if (document.documentClasses & DocumentClassHTML) return WtfAbi::MakeString(u"text/html");
    return String();
}

double ResponseTimeOf(const Document& document) {
    RequireNoFrame(document, "WebCore::ResourceResponseBase::lastModified");
    if (const Dom::LoadedPage* page = Dom::LoadedPageOf(document); page && !page->lastModified.empty()) {
        const double milliseconds = _ZN3WTF37parseDateFromNullTerminatedCharactersEPKc(page->lastModified.c_str());
        if (std::isfinite(milliseconds)) return milliseconds / 1000;
    }
    return _ZN3WTF8WallTime3nowEv().m_value;
}

}

extern "C" {

Document* APS5_VABI _ZNK7WebCore8Document11topDocumentEv(const Document* self) {
    return &Dom::TopDocumentOf(CheckedDocument(self, __func__));
}

void APS5_VABI _ZN7WebCore8Document23setAsRunningUserScriptsEv(Document* self) {
    Dom::TopDocumentOf(CheckedDocument(self, __func__)).isRunningUserScripts = true;
}

bool APS5_VABI _ZNK7WebCore8Document20isRunningUserScriptsEv(const Document* self) {
    return Dom::TopDocumentOf(CheckedDocument(self, __func__)).isRunningUserScripts;
}

void APS5_VABI _ZN7WebCore8Document24setShouldCreateRenderersEb(Document* self, bool shouldCreateRenderers) {
    CheckedDocument(self, __func__).createRenderers = shouldCreateRenderers;
}

void APS5_VABI _ZN7WebCore8Document25startTrackingStyleRecalcsEv(Document* self) {
    CheckedDocument(self, __func__).styleRecalcCount = 0;
}

unsigned APS5_VABI _ZNK7WebCore8Document16styleRecalcCountEv(const Document* self) {
    const std::uint32_t count = Dom::Readable(reinterpret_cast<const std::uint32_t*>(reinterpret_cast<std::uintptr_t>(self) + StyleRecalcCountOffset()), __func__);
    if (Dom::TypeOf(Dom::Readable(static_cast<const Node*>(self), __func__)) == Dom::NodeType::Document) RequireNoPage(*self, "WebCore::Document::resolveStyle");
    return count;
}

void APS5_VABI _ZN7WebCore8Document28setNeedsDOMWindowResizeEventEv(Document* self) {
    Document& document = CheckedDocument(self, __func__);
    RequireNoPage(document, "WebCore::Page::scheduleRenderingUpdate");
    document.needsDOMWindowResizeEvent = true;
}

unsigned APS5_VABI _ZNK7WebCore8Document22wheelEventHandlerCountEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (document.wheelEventTargets || Dom::UnsupportedStateOf(document).hasWheelEventHandler) NotImplemented_nid_no_patch("WebCore::Document::wheelEventTargets");
    return 0;
}

WebCore::ViewportArguments613 APS5_VABI _ZNK7WebCore8Document17viewportArgumentsEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    RequireNoFrame(document, "WebCore::Page::overrideViewportArguments");
    return document.viewportArguments;
}

bool APS5_VABI _ZN7WebCore8Document56hasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE(Document* self, const RegistrableDomain* domain) {
    const Document& document = CheckedDocument(self, __func__);
    return WtfAbi::EqualStrings(document.registrableDomainRequestedPageSpecificStorageAccessWithUserInteraction.impl, Checked(domain, __func__).domain.impl);
}

void APS5_VABI _ZN7WebCore8Document59setHasRequestedPageSpecificStorageAccessWithUserInteractionERKNS_17RegistrableDomainE(Document* self, const RegistrableDomain* domain) {
    Document& document = CheckedDocument(self, __func__);
    document.registrableDomainRequestedPageSpecificStorageAccessWithUserInteraction = Checked(domain, __func__).domain;
}

void APS5_VABI _ZN7WebCore8Document16setXMLStandaloneEb(Document* self, bool isStandalone) {
    CheckedDocument(self, __func__).xmlStandalone = isStandalone ? XmlStandalone::Standalone : XmlStandalone::NotStandalone;
}

ExceptionOrVoid APS5_VABI _ZN7WebCore8Document13setXMLVersionERKN3WTF6StringE(Document* self, const String* version) {
    Document& document = CheckedDocument(self, __func__);
    const String& newVersion = Checked(version, __func__);
    if (!WtfAbi::EqualsLiteral(newVersion.impl, "1.0")) return ExceptionOrVoid(DomException{NotSupportedError, nullptr});
    document.xmlVersion = newVersion;
    return ExceptionOrVoid();
}

String APS5_VABI _ZNK7WebCore8Document11contentTypeEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (document.overriddenMIMEType.impl) return document.overriddenMIMEType;
    if (const Dom::LoadedPage* page = Dom::LoadedPageOf(document); page && page->mimeType.impl) return page->mimeType;
    RequireNoFrame(document, "WebCore::DocumentLoader::currentContentType");
    String mimeType = SuggestedMimeType(document);
    return mimeType.impl ? mimeType : WtfAbi::MakeString(u"application/xml");
}

String APS5_VABI _ZNK7WebCore8Document10designModeEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (document.designMode == DesignMode::Inherit) RequireNoFrame(document, "WebCore::Document::parentDocument");
    return WtfAbi::MakeString(document.designMode == DesignMode::On ? u"on" : u"off");
}

String APS5_VABI _ZNK7WebCore8Document12lastModifiedEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    const auto time = static_cast<std::int64_t>(document.overrideLastModified.hasValue ? document.overrideLastModified.value : ResponseTimeOf(document));
    GuestTm local{};
    if (!localtime_r_nid_postfix(&time, &local)) throw std::overflow_error(std::string(__func__) + ": time out of range");
    char text[64];
    const int length = std::snprintf(text, sizeof(text), "%02d/%02d/%04d %02d:%02d:%02d", local.tm_mon + 1, local.tm_mday, 1900 + local.tm_year, local.tm_hour, local.tm_min, local.tm_sec);
    return WtfAbi::MakeString(std::u16string(text, text + length));
}

void APS5_VABI _ZN7WebCore8Document10setCharsetERKN3WTF6StringE(Document* self, const String* charset) {
    const Document& document = CheckedDocument(self, __func__);
    Checked(charset, __func__);
    if (document.decoder) NotImplemented_nid_no_patch("WebCore::TextResourceDecoder::setEncoding");
    RequireNoPage(document, "WebCore::TextResourceDecoder::setEncoding");
}

String APS5_VABI _ZNK7WebCore8Document31defaultCharsetForLegacyBindingsEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (!document.settings) NotImplemented_nid_no_patch(__func__);
    const Settings& settings = Dom::Readable(static_cast<const Settings*>(document.settings), __func__);
    return settings.values.defaultTextEncodingName;
}

String APS5_VABI _ZNK7WebCore8Document28characterSetWithUTF8FallbackEv(const Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (document.decoder) NotImplemented_nid_no_patch("WebCore::TextResourceDecoder::encoding");
    const Dom::LoadedPage* page = Dom::LoadedPageOf(document);
    return page ? page->encoding : WtfAbi::MakeString(u"UTF-8");
}

String APS5_VABI _ZNK7WebCore8Document31displayStringModifiedByEncodingERKN3WTF6StringE(const Document* self, const String* string) {
    if (CheckedDocument(self, __func__).decoder) NotImplemented_nid_no_patch("WebCore::TextResourceDecoder::encoding");
    return Checked(string, __func__);
}

Element* APS5_VABI _ZN7WebCore8Document13activeElementEv(Document* self) {
    const Document& document = CheckedDocument(self, __func__);
    if (document.focusedElement) NotImplemented_nid_no_patch("WebCore::TreeScope::focusedElementInScope");
    RequireNoPage(document, "WebCore::TreeScope::focusedElementInScope");
    return Dom::BodyOrFramesetOf(document);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document3dirEv(const Document* self) {
    const Element* element = Dom::DocumentElementOf(CheckedDocument(self, __func__));
    if (!element || !Dom::HasElementName(*element, Dom::ElementName::HTML_html)) return &Dom::NullAtom();
    return &Dom::ValidDirectionValue(Dom::AttributeValue(*element, Dom::NodeName::dirAttr));
}

void APS5_VABI _ZN7WebCore8Document6setDirERKN3WTF10AtomStringE(Document* self, const AtomString* value) {
    Element* element = Dom::DocumentElementOf(CheckedDocument(self, __func__));
    const String& direction = Checked(value, __func__).string;
    if (element && Dom::HasElementName(*element, Dom::ElementName::HTML_html)) Dom::SetAttribute(*element, Dom::NodeName::dirAttr, direction);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document7bgColorEv(const Document* self) {
    return &BodyAttribute(self, Dom::NodeName::bgcolorAttr, __func__);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document7fgColorEv(const Document* self) {
    return &BodyAttribute(self, Dom::NodeName::textAttr, __func__);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document10alinkColorEv(const Document* self) {
    return &BodyAttribute(self, Dom::NodeName::alinkAttr, __func__);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document10vlinkColorEv(const Document* self) {
    return &BodyAttribute(self, Dom::NodeName::vlinkAttr, __func__);
}

const AtomString* APS5_VABI _ZNK7WebCore8Document20linkColorForBindingsEv(const Document* self) {
    return &BodyAttribute(self, Dom::NodeName::linkAttr, __func__);
}

void APS5_VABI _ZN7WebCore8Document10setBgColorERKN3WTF6StringE(Document* self, const String* value) {
    SetBodyAttribute(self, Dom::NodeName::bgcolorAttr, value, __func__);
}

void APS5_VABI _ZN7WebCore8Document10setFgColorERKN3WTF6StringE(Document* self, const String* value) {
    SetBodyAttribute(self, Dom::NodeName::textAttr, value, __func__);
}

void APS5_VABI _ZN7WebCore8Document13setAlinkColorERKN3WTF6StringE(Document* self, const String* value) {
    SetBodyAttribute(self, Dom::NodeName::alinkAttr, value, __func__);
}

void APS5_VABI _ZN7WebCore8Document13setVlinkColorERKN3WTF6StringE(Document* self, const String* value) {
    SetBodyAttribute(self, Dom::NodeName::vlinkAttr, value, __func__);
}

void APS5_VABI _ZN7WebCore8Document23setLinkColorForBindingsERKN3WTF6StringE(Document* self, const String* value) {
    SetBodyAttribute(self, Dom::NodeName::linkAttr, value, __func__);
}

}
