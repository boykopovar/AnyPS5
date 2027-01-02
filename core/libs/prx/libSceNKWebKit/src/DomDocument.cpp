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
 * Copyright (C) 2005-2017 Apple Inc. All rights reserved.
 * Copyright (C) 2010 Patrick Gansterer <paroga@paroga.com>
 *
 * Derived from Source/WTF/wtf/text/StringHasher.h@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

/*
* Copyright (C) 2010 Google Inc. All rights reserved.
*
* Derived from Source/WTF/wtf/UUID.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 */

/*
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Derived from Source/WebCore/page/SecurityPolicy.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Google, Inc. ("Google") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2011 Google Inc. All Rights Reserved.
 *
 * Derived from Source/WebCore/dom/SecurityContext.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE, INC. ``AS IS'' AND ANY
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
 *
 */

#include "prx/libSceNKWebKit/src/DomDocument.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/DocumentDecoder.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/GuardVirtualTable.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/UserGestureIndicatorAbi.hpp"
#include "prx/libSceNKWebKit/src/WebCoreSettings.hpp"
#include "prx/libSceNKWebKit/src/WtfAtomString.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <initializer_list>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace NKWebKit::Dom {

using namespace WebCoreAbi;

namespace {

constexpr char ScriptExecutionContextName[] = "WebCore::ScriptExecutionContext";
constexpr char FontSelectorClientName[] = "WebCore::FontSelectorClient";
constexpr char FrameDestructionObserverName[] = "WebCore::FrameDestructionObserver";
constexpr char LoggerObserverName[] = "WTF::Logger::Observer";
constexpr char CanvasObserverName[] = "WebCore::CanvasObserver";

std::uint64_t globalTreeVersion = 0;

unsigned AddHalves(unsigned hash, std::uint32_t value) {
    hash += value & 0xffff;
    hash = (hash << 16) ^ (((value >> 16) << 11) ^ hash);
    return hash + (hash >> 11);
}

unsigned AddValue(unsigned hash, std::uint64_t value) {
    return AddHalves(AddHalves(hash, static_cast<std::uint32_t>(value)), static_cast<std::uint32_t>(value >> 32));
}

unsigned FinishHash(unsigned hash) {
    hash ^= hash << 3;
    hash += hash >> 5;
    hash ^= hash << 2;
    hash += hash >> 15;
    hash ^= hash << 10;
    return hash ? hash : 0x0080'0000;
}

std::uint64_t GenerateThreadSafeIdentifier() {
    static std::atomic<std::uint64_t> current{0};
    return ++current;
}

OwnedUrl CopyOf(const WtfAbi::URL& url) {
    if (url.impl) url.impl->refCount += 2;
    return OwnedUrl(url);
}

String StringOf(const WtfAbi::URL& url) {
    if (url.impl) url.impl->refCount += 2;
    return String(url.impl);
}

bool IsEmpty(const WtfAbi::URL& url) {
    return !url.impl || !url.impl->length;
}

const void* UrlEncodingOf(const Document& document) {
    if (document.decoder) NotImplemented_nid_no_patch("WebCore::TextResourceDecoder::encodingForURLParsing");
    const LoadedPage* page = LoadedPageOf(document);
    return page ? QueryEncodingOf(UnitsOf(page->encoding.impl)) : nullptr;
}

bool IsBaseUrlSchemeAllowed(const WtfAbi::URL& url) {
    return !_ZNK3WTF3URL10protocolIsEPKc(&url, "data") && !_ZNK3WTF3URL20protocolIsJavaScriptEv(&url);
}

bool ShouldIgnoreHost(const WtfAbi::URL& url) {
    return std::ranges::any_of(std::initializer_list<const char*>{"data", "about", "javascript", "file"},
        [&](const char* protocol) { return _ZNK3WTF3URL10protocolIsEPKc(&url, protocol); });
}

bool ShouldInheritOriginFromOwner(const WtfAbi::URL& url) {
    const std::u16string text = UnitsOf(url.impl);
    const std::u16string address = text.substr(0, text.find_first_of(u"?#"));
    return address.empty() || address == u"about:blank" || address == u"about:srcdoc";
}

void ApplySettings(SecurityOrigin& object, const OriginSettings& settings) {
    WithSecurityOriginLayout([&]<typename TOrigin>(std::type_identity<TOrigin>) {
        auto& origin = reinterpret_cast<TOrigin&>(object);
        origin.needsStorageAccessFromFileURLsQuirk = settings.needsStorageAccessFromFilesQuirk;
        if (!settings.isWebSecurityEnabled || (origin.isLocal && settings.allowsUniversalAccessFromFiles)) origin.universalAccess = true;
        else if (origin.isLocal && !settings.allowsFileAccessFromFiles) origin.enforcesFilePathSeparation = true;
        if constexpr (!std::is_same_v<TOrigin, SecurityOrigin>)
            origin.storageBlockingPolicy = static_cast<decltype(origin.storageBlockingPolicy)>(settings.storageBlockingPolicy);
    });
}

SecurityOriginPolicy* CreateOriginPolicy(WebCore::Ref<SecurityOrigin> origin) {
    return new (_ZN3WTF10fastMallocEm(sizeof(SecurityOriginPolicy))) SecurityOriginPolicy{1, std::exchange(origin.m_ptr, nullptr)};
}

void InitializeSecurityContext(Document& document) {
    const LoadedPage* page = LoadedPageOf(document);
    document.cookieURL = page ? CopyOf(document.url) : ParseUrl(WtfAbi::URL{}, String(WtfAbi::EmptyStringImpl()));
    const bool isBlob = page && _ZNK3WTF3URL10protocolIsEPKc(&document.url, "blob");
    UnsupportedStateOf(document).isOriginUnknown = isBlob;
    auto origin = page && !isBlob ? _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&document.url) : _ZN7WebCore14SecurityOrigin12createUniqueEv();
    if (page) ApplySettings(*origin.m_ptr, page->originSettings);
    document.context.securityOriginPolicy = CreateOriginPolicy(std::move(origin));
    document.context.haveInitializedSecurityOrigin = !page || !ShouldInheritOriginFromOwner(document.url);
}

void DestroySvgExtensions(SvgDocumentExtensions* extensions) {
    if (!extensions) return;
    if (extensions->resources || extensions->pendingResources || extensions->pendingResourcesForRemoval || extensions->rebuildElements.buffer || extensions->resourcesCache->cache)
        NotImplemented_nid_no_patch("WebCore::SVGDocumentExtensions::~SVGDocumentExtensions");
    _ZN3WTF8fastFreeEPv(extensions->resourcesCache);
    extensions->~SvgDocumentExtensions();
    _ZN3WTF8fastFreeEPv(extensions);
}

void ReleasePolicy(SecurityOriginPolicy* policy) {
    if (!policy || --policy->refCount) return;
    if (policy->securityOrigin) policy->securityOrigin->deref();
    _ZN3WTF8fastFreeEPv(policy);
}

}

void ReleaseConsoleMessageListener(StringCallback* listener) {
    if (!listener) return;
    if (listener->refCount == 1) listener->vtable->deletingDestructor(listener);
    else --listener->refCount;
}

SvgDocumentExtensions& EnsureSvgExtensions(Document& document) {
    if (document.svgExtensions) return *document.svgExtensions;
    RequireNoPage(document, "WebCore::Page::isVisible");
    auto* cache = new (_ZN3WTF10fastMallocEm(sizeof(SvgResourcesCache))) SvgResourcesCache{};
    document.svgExtensions = new (_ZN3WTF10fastMallocEm(sizeof(SvgDocumentExtensions))) SvgDocumentExtensions{.document = &document, .resourcesCache = cache};
    return *document.svgExtensions;
}

unsigned DocumentsMapTraits::Hash(const Key& key) {
    constexpr unsigned InitialHash = 0x9e37'79b9;
    return FinishHash(AddValue(AddValue(InitialHash, key.object), key.processIdentifier));
}

DocumentsMap& AllDocumentsMap() {
    static DocumentsMap documents;
    return documents;
}

Document* DocumentByIdentifier(const ScriptExecutionContextIdentifier& identifier) {
    const auto* entry = AllDocumentsMap().Find(identifier);
    return entry ? entry->document : nullptr;
}

void RequireNoFrame(const Document& document, const char* function) {
    if (document.frame && document.frame->ptr) NotImplemented_nid_no_patch(function);
}

void RequireNoPage(const Document& document, const char* function) {
    RequireNoFrame(document, function);
    if (LoadedPageOf(document)) NotImplemented_nid_no_patch(function);
}

Document& TopDocumentOf(const Document& document) {
    RequireNoFrame(document, "WebCore::Frame::mainFrame");
    return const_cast<Document&>(document);
}

Document& EnsureTemplateDocument(Document& document) {
    if (document.templateDocumentHost && document.templateDocumentHost->ptr) return document;
    if (document.templateDocument) return *document.templateDocument;
    Document& templateDocument = *CreateDocument(IsHtmlDocument(document), {false, false, {}, {}, document.settings}, _ZN3WTF13aboutBlankURLEv()).Leak();
    document.templateDocument = &templateDocument;
    Node* contextDocument = document.contextDocument ? static_cast<Node*>(document.contextDocument->ptr) : nullptr;
    templateDocument.contextDocument = CreateWeakPointer(contextDocument ? *contextDocument : document);
    ReleaseWeakImpl(std::exchange(templateDocument.templateDocumentHost, CreateWeakPointer(document)));
    return templateDocument;
}

void InitializeDocument(Document& document, const WtfAbi::URL& url, std::uint16_t documentClasses) {
    document.context.vtable = GuardVirtualTable<ScriptExecutionContextName, 64>();
    document.fontSelectorClientVtable = GuardVirtualTable<FontSelectorClientName, 16>();
    document.frameDestructionObserverVtable = GuardVirtualTable<FrameDestructionObserverName, 16>();
    document.loggerObserverVtable = GuardVirtualTable<LoggerObserverName, 16>();
    document.canvasObserverVtable = GuardVirtualTable<CanvasObserverName, 16>();

    document.documentClasses = documentClasses;
    document.context.identifier = {GenerateThreadSafeIdentifier(), _ZN7WebCore7Process10identifierEv()};
    document.domTreeVersion = ++globalTreeVersion;
    if (!(documentClasses & DocumentClassHTML)) document.xmlVersion = WtfAbi::MakeString(u"1.0");
    AllDocumentsMap().Add(document.context.identifier).entry->document = &document;
    if (!IsEmpty(url)) SetDocumentUrl(document, url);
    InitializeSecurityContext(document);
    ApplyResponsePolicies(document);
    if (const LoadedPage* page = LoadedPageOf(document)) document.contentLanguage = page->contentLanguage;
}

void DestroyDocumentMembers(Document& document) {
    DocumentsMap& documents = AllDocumentsMap();
    documents.Remove(documents.Find(document.context.identifier));
    document.ranges.Destroy();
    if (document.templateDocument) ReleaseWeakImpl(std::exchange(document.templateDocument->templateDocumentHost, nullptr));
    ReleaseConsoleMessageListener(std::exchange(document.consoleMessageListener, nullptr));
    ReleaseWeakImpl(std::exchange(document.templateDocumentHost, nullptr));
    if (Document* templateDocument = std::exchange(document.templateDocument, nullptr)) Release(*templateDocument);
    DestroySvgExtensions(std::exchange(document.svgExtensions, nullptr));
    ReleaseWeakImpl(std::exchange(document.contextDocument, nullptr));
    ReleasePolicy(std::exchange(document.context.securityOriginPolicy, nullptr));
    WebCoreAbi::SettingsHandle(std::exchange(document.settings, nullptr)).reset();
}

void SetDocumentUrl(Document& document, const WtfAbi::URL& url) {
    OwnedUrl newUrl = CopyOf(IsEmpty(url) ? _ZN3WTF13aboutBlankURLEv() : url);
    if (WtfAbi::EqualStrings(newUrl.impl, document.url.impl)) return;
    if (ShouldIgnoreHost(newUrl)) _ZN3WTF3URL14setHostAndPortENS_10StringViewE(&newUrl, {nullptr, 0, true});
    document.url = std::move(newUrl);
    document.documentURI = StringOf(document.url);
    UpdateBaseUrl(document);
}

OwnedUrl ParseUrl(const WtfAbi::URL& base, const String& relative, const void* queryEncoding) {
    OwnedUrl result;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&result, &base, &relative, queryEncoding);
    return result;
}

void UpdateBaseUrl(Document& document) {
    RequireNoFrame(document, "WebCore::Document::fallbackBaseURL");
    if (!IsEmpty(document.baseElementURL)) document.baseURL = document.baseElementURL;
    else if (!IsEmpty(document.baseURLOverride)) document.baseURL = document.baseURLOverride;
    else document.baseURL = ParseUrl(WtfAbi::URL{}, document.documentURI);
    if (!IsValid(document.baseURL)) document.baseURL = OwnedUrl();
}

void SetBaseElementUrl(Document& document, const String& href) {
    RequireNoFrame(document, "WebCore::Document::fallbackBaseURL");
    OwnedUrl url;
    if (href.impl && href.impl->length) url = ParseUrl(ParseUrl(WtfAbi::URL{}, document.documentURI), href);
    if (WtfAbi::EqualStrings(url.impl, document.baseElementURL.impl) || !IsBaseUrlSchemeAllowed(url)) return;
    const auto answer = AllowsBaseUrl(document, url);
    if (answer == ContentPolicy::Answer::Blocked) return;
    if (answer == ContentPolicy::Answer::Unknown) UnsupportedStateOf(document).isBaseUrlUnknown = true;
    document.baseElementURL = std::move(url);
    UpdateBaseUrl(document);
}

OwnedUrl CompleteUrl(const Document& document, const String& url, bool isUtf8Forced) {
    if (!url.impl) return OwnedUrl();
    RequireNoFrame(document, "WebCore::Document::parentDocument");
    const void* encoding = isUtf8Forced ? nullptr : UrlEncodingOf(document);
    if (UnsupportedStateOf(document).isBaseUrlUnknown) NotImplemented_nid_no_patch("WebCore::ContentSecurityPolicy::allowBaseURI");
    return ParseUrl(document.baseURL, url, encoding);
}

OwnedUrl CompleteFallbackUrl(const Document& document, const String& url, bool isUtf8Forced) {
    RequireNoFrame(document, "WebCore::Document::fallbackBaseURL");
    return ParseUrl(ParseUrl(WtfAbi::URL{}, document.documentURI), url, isUtf8Forced ? nullptr : UrlEncodingOf(document));
}

SecurityOrigin& SecurityOriginOf(const Document& document) {
    if (UnsupportedStateOf(document).isOriginUnknown) NotImplemented_nid_no_patch("WebCore::ThreadableBlobRegistry::getCachedOrigin");
    return *document.context.securityOriginPolicy->securityOrigin;
}

void EnforceSandbox(Document& document, std::uint32_t flags) {
    ScriptExecutionContext& context = document.context;
    context.sandboxFlags |= static_cast<std::int32_t>(flags);
    if (flags & ContentPolicy::SandboxScripts) DisableScripting(document);
    bool& isOriginUnknown = UnsupportedStateOf(document).isOriginUnknown;
    if (!(flags & ContentPolicy::SandboxOrigin) || (!isOriginUnknown && ViewSecurityOrigin(SecurityOriginOf(document)).isUnique)) return;
    isOriginUnknown = false;
    ReleasePolicy(std::exchange(context.securityOriginPolicy, CreateOriginPolicy(_ZN7WebCore14SecurityOrigin12createUniqueEv())));
}

String CreateUniqueOriginIdentifier() {
    std::uint32_t random[4];
    _ZN3WTF29cryptographicallyRandomValuesEPvm(random, sizeof(random));
    char text[48];
    const int length = std::snprintf(text, sizeof(text), "null:%08x-%04x-4%03x-%x%03x-%04x%08x", random[0], random[1] >> 16, random[1] & 0xfff,
        random[2] >> 30 | 8, random[2] >> 16 & 0xfff, random[2] & 0xffff, random[3]);
    return WtfAbi::MakeString(std::u16string(text, text + length));
}

}
