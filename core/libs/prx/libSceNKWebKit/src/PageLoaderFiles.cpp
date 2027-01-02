// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/cache/CachedResourceLoader.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/SubresourceLoader.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/CrossOriginAccessControl.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/cache/CachedCSSStyleSheet.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/css/StyleRuleImport.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/loader/TextResourceDecoder.cpp
/*
    Copyright (C) 1998 Lars Knoll (knoll@mpi-hd.mpg.de)
    Copyright (C) 2001 Dirk Mueller (mueller@kde.org)
    Copyright (C) 2002 Waldo Bastian (bastian@kde.org)
    Copyright (C) 2004-2017 Apple Inc. All rights reserved.
    Copyright (C) 2009 Torch Mobile Inc. http://www.torchmobile.com/

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    along with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.

    This class provides all functionality needed for loading images, style sheets and html
    pages from the web. It has a memory cache for these objects.
*/
/*
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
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
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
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
 * Copyright (C) 2008-2021 Apple Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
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
/*
    Copyright (C) 1998 Lars Knoll (knoll@mpi-hd.mpg.de)
    Copyright (C) 2001 Dirk Mueller (mueller@kde.org)
    Copyright (C) 2002 Waldo Bastian (bastian@kde.org)
    Copyright (C) 2006 Samuel Weinig (sam.weinig@gmail.com)
    Copyright (C) 2004-2017 Apple Inc. All rights reserved.

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    along with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/
/*
 * (C) 1999-2003 Lars Knoll (knoll@kde.org)
 * (C) 2002-2003 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2002-2017 Apple Inc. All rights reserved.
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
    Copyright (C) 1999 Lars Knoll (knoll@mpi-hd.mpg.de)
    Copyright (C) 2003-2017 Apple Inc. All rights reserved.
    Copyright (C) 2005, 2006, 2007 Alexey Proskuryakov (ap@nypop.com)

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    along with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/

#include "prx/libSceNKWebKit/src/PageLoader.hpp"

#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DataAddress.hpp"
#include "prx/libSceNKWebKit/src/DocumentPolicy.hpp"
#include "prx/libSceNKWebKit/src/DomDocument.hpp"
#include "prx/libSceNKWebKit/src/HttpCookies.hpp"
#include "prx/libSceNKWebKit/src/LocalFile.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/src/SecurityOriginView.hpp"
#include "prx/libSceNKWebKit/src/SheetImports.hpp"
#include "prx/libSceNKWebKit/src/UnitText.hpp"
#include "prx/libSceNKWebKit/src/WtfLanguageAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit {

namespace {

constexpr const char* kPageLoad = "NKWebKit page load";
constexpr int kMaximumRedirects = 20;
constexpr int kFirstErrorStatus = 400;
constexpr std::uint32_t kSdkVersion500 = 0x05000000;
constexpr std::string_view kNullOrigin = "nullOrigin";
constexpr double kLongestHoldOfImageData = 0.5;

[[noreturn]] void Stop(const std::string& reason) {
    NotImplemented_nid_no_patch((std::string(kPageLoad) + ": " + reason).c_str());
}

std::string TextOf(const WtfAbi::URL& url) {
    return EncodeUtf8(Dom::UnitsOf(url.impl));
}

std::string Latin1Of(const WtfAbi::String& text) {
    return text.impl ? Latin1Bytes(WtfAbi::ViewOf(text.impl)) : std::string();
}

std::string WithoutFragment(std::string text) {
    return text.substr(0, text.find('#'));
}

bool IsAllowedPort(const WtfAbi::URL& url) {
    return _ZN3WTF11portAllowedERKNS_3URLE(&url);
}

bool IsOwn(const Dom::Document& document, const WtfAbi::URL& url) {
    return _ZNK7WebCore14SecurityOrigin10canRequestERKN3WTF3URLE(&Dom::SecurityOriginOf(document), &url);
}

std::string DomainOf(const std::string& host) {
    const auto text = WtfAbi::MakeString(Latin1Text(host));
    const auto domain = Latin1Of(_ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&text));
    return domain.empty() ? host : domain;
}

std::string DomainOfAddress(const WtfAbi::URL& url) {
    const auto host = ParseURL(TextOf(url)).host;
    return host.empty() ? std::string(kNullOrigin) : DomainOf(host);
}

bool IsOfSameSite(const Dom::Document& document, const RequestURL& url) {
    const auto origin = WebCoreAbi::ViewSecurityOrigin(Dom::SecurityOriginOf(document));
    return !origin.isUnique && Latin1Of(origin.data.protocol) == url.scheme && DomainOf(Latin1Of(origin.data.host)) == DomainOf(url.host);
}

std::string OriginOf(const Dom::Document& document, const PageFile& file) {
    return file.hasOpaqueOrigin ? "null" : Latin1Of(_ZNK7WebCore14SecurityOrigin8toStringEv(&Dom::SecurityOriginOf(document)));
}

bool SendsSignIns(CrossOriginMode mode) { return mode != CrossOriginMode::Anonymous; }

bool UsesSignIns(const PageFile& file) {
    return SendsSignIns(file.request.crossOrigin) || !file.isCrossOrigin;
}

bool PassesAccessCheck(const Dom::Document& document, const PageFile& file, const HttpResponse& response) {
    const bool usesCredentials = file.request.crossOrigin == CrossOriginMode::UseCredentials;
    const auto allowed = response.Header("access-control-allow-origin");
    if (allowed == "*" && !usesCredentials) return true;
    return allowed == OriginOf(document, file) && (!usesCredentials || response.Header("access-control-allow-credentials") == "true");
}

bool PassesResourcePolicy(const Dom::Document& document, const PageFile& file, const HttpResponse& response) {
    const auto header = response.Header("cross-origin-resource-policy");
    const auto policy = StripSpace(header);
    if (policy == "same-origin") return false;
    if (policy != "same-site") return true;
    const auto origin = WebCoreAbi::ViewSecurityOrigin(Dom::SecurityOriginOf(document));
    const auto url = ParseURL(TextOf(file.request.url));
    if (origin.isUnique || DomainOf(Latin1Of(origin.data.host)) != DomainOf(url.host)) return false;
    return Latin1Of(origin.data.protocol) != "http" || url.scheme != "https";
}

std::string AcceptedTypesOf(FileKind kind) {
    if (kind == FileKind::Sheet) return "text/css,*/*;q=0.1";
    if (kind != FileKind::Image) return "*/*";
    return std::string(ProgramBuiltBefore(kSdkVersion500) ? "" : "image/webp,") + "image/png,image/svg+xml,image/*;q=0.8,*/*;q=0.5";
}

const char* DestinationOf(FileKind kind) {
    switch (kind) {
    case FileKind::Image:
        return "image";
    case FileKind::Script:
        return "script";
    case FileKind::Font:
        return "font";
    case FileKind::Track:
        return "track";
    case FileKind::Raw:
        return "empty";
    default:
        return "style";
    }
}

std::vector<std::string> HeadersFor(const Page& page, const DocumentLoad& load, const PageFile& file, const std::string& userAgent) {
    const auto version = ProgramWebKitVersion();
    const auto& document = load.content->Document();
    const auto& url = file.request.url;
    std::vector<std::string> headers;
    if (file.request.crossOrigin != CrossOriginMode::None) headers.push_back("Origin: " + OriginOf(document, file));
    headers.push_back("Accept: " + AcceptedTypesOf(file.requestedKind));
    if (const auto referrer = Latin1Of(file.referrer); !referrer.empty()) headers.push_back("Referer: " + referrer);
    if (version == WebKitVersion::V616 && !file.hasLostMetadata && WebCoreAbi::IsPotentiallyTrustworthy(url)) {
        headers.push_back(std::string("Sec-Fetch-Dest: ") + DestinationOf(file.requestedKind));
        headers.push_back(std::string("Sec-Fetch-Mode: ") + (file.request.crossOrigin == CrossOriginMode::None ? "no-cors" : "cors"));
        headers.push_back(std::string("Sec-Fetch-Site: ") + (file.isUpToOtherSites ? "cross-site" : file.isUpToOtherOrigins ? "same-site" : "same-origin"));
    }
    if (version == WebKitVersion::V610 && static_cast<const Preferences&>(*page.preferences).GetBool(u"DoNotTrackEnabled")) headers.emplace_back("DNT: 1");
    headers.push_back("User-Agent: " + userAgent);
    if (version == WebKitVersion::V616 && load.type == LoadType::ReloadFromOrigin) headers.insert(headers.end(), {"Pragma: no-cache", "Cache-Control: no-cache"});
    if (const auto languages = PreferredLanguages_nid_no_patch(); !languages.empty()) headers.push_back("Accept-Language: " + languages);
    if (const auto cookies = CookieHeader(static_cast<const WebsiteDataStore&>(*page.configuration->websiteDataStore).cookies, url); !cookies.empty()) headers.push_back("Cookie: " + cookies);
    return headers;
}

bool IsSheetTypeAllowed(const Dom::Document& document, const PageFile& file) {
    constexpr std::string_view sheetType = "text/css";
    const auto& type = file.mimeType;
    const auto options = file.response.Header("x-content-type-options");
    if (EqualsIgnoringAsciiCase(StripSpace(std::string_view(options).substr(0, options.find(','))), "nosniff") && type != sheetType) return false;
    if (Dom::InQuirksMode(document) && !file.isUpToOtherOrigins) return true;
    const auto slash = type.find('/');
    const bool isValid = slash != std::string::npos && slash != 0 && slash + 1 != type.size();
    return !isValid || type == sheetType || type == "application/x-unknown-content-type";
}

std::string BoundaryOf(const HttpResponse& response) {
    constexpr std::string_view name = "boundary=";
    const auto type = response.Header("content-type");
    const auto position = type.find(name);
    if (position == std::string::npos) return {};
    auto value = std::string_view(type).substr(position + name.size());
    value = StripSpace(value.substr(0, value.find(';')));
    if (value.size() > 1 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    return value.empty() ? std::string() : "--" + std::string(value);
}

ContentPolicy::Answer AnswerOfPolicies(Dom::Document& document, const DocumentFile& request, const ContentPolicy::Address& address) {
    const auto& policies = Dom::PolicyOf(document).policies;
    const auto answer = AnswerForFile(policies, request.kind, address, request.nonce);
    if (answer == ContentPolicy::Answer::Unknown) Stop("a policy for the file " + TextOf(request.url));
    return answer;
}

}  // namespace

void PageLoader::webPageTellNetworkRequests() {
    const bool isLoadingPage = arrivingLoad || (provisionalLoad && provisionalLoad->usesNetwork);
    const bool isLoadingFile = link->document && link->document->files && link->document->files->HasTrackedFile();
    post([value = isLoadingPage || isLoadingFile](PageLoader& loader) { loader.setNetworkRequestsInProgress(value); });
}

void PageLoader::webPageReadLinkHeader(DocumentLoad& load, Dom::Document& document) {
    auto& files = *load.files;
    files.namedInHeader = files.finder.ReadHeaders(document, load.response.Header("referrer-policy"), Latin1Text(load.response.Header("link")));
    std::erase_if(files.namedInHeader, [&](DocumentFile& request) {
        const auto answer = AnswerOfPolicies(document, request, ContentPolicy::AddressOf(request.url));
        request.isDecided = true;
        request.isRefused = answer == ContentPolicy::Answer::Blocked;
        return request.isRefused && request.kind != FileKind::Raw;
    });
}

void PageLoader::webPageFindFiles(const Load& load) {
    auto& files = *load->files;
    if (files.isFinished) return;
    auto found = std::exchange(files.namedInHeader, {});
    std::ranges::move(files.finder.FindNew(load->content->TakePlacedElements()), std::back_inserter(found));
    for (auto& request : found) {
        SheetUse use{{}, request.integrity, request.owner, request.isInactive, request.isAlternate};
        if (request.kind != FileKind::StyleText) {
            webPageRequestFile(load, std::move(request), std::move(use));
            continue;
        }
        const auto& encoding = load->content->KnownEncoding();
        const auto name = KnownNameOf(encoding.decodedAs);
        use.parents.push_back(WithoutFragment(TextOf(request.url)));
        webPageReadSheetText(load, request.text, request.url, name.empty() ? encoding.name : std::u16string(name), use);
    }
}

bool PageLoader::webPageMayRequestFile(const Load& load, const DocumentFile& request, const WtfAbi::URL& url, bool isRedirected) {
    auto& document = load->content->Document();
    if (!Dom::IsValid(url)) return false;
    const bool isBlob = ParseURL(TextOf(url)).scheme == "blob";
    if (!isBlob && !_ZNK7WebCore14SecurityOrigin10canDisplayERKN3WTF3URLE(&Dom::SecurityOriginOf(document), &url)) return false;
    const auto& policies = Dom::PolicyOf(document).policies;
    if (!request.isDecided || isRedirected) {
        auto address = ContentPolicy::AddressOf(url);
        address.isRedirected = isRedirected;
        if (AnswerOfPolicies(document, request, address) == ContentPolicy::Answer::Blocked) return false;
    }
    const auto security = Dom::IsAddressSecure(document, url);
    if (security == ContentPolicy::Answer::Allowed) return true;
    if (security == ContentPolicy::Answer::Unknown) Stop("a file whose address may not be secure");
    if (policies.BlocksMixedContent() || request.kind != FileKind::Image) return false;
    post(&PageLoader::didDisplayInsecureContent);
    return true;
}

void PageLoader::AskForLoadedDomains(std::function<void(const std::vector<std::string>&)> answer, const char* function) {
    struct Answer {
        std::vector<std::string> domains;
        bool isComplete = true;
    };
    const auto read = std::make_shared<Answer>();
    if (HasReadableWebPage()) {
        postToWebPage([read](PageLoader& loader) {
            const auto& load = loader.link->document;
            read->domains = loader.page.loadedSubresourceDomains;
            if (!load || !load->files) return;
            const auto own = DomainOfAddress(load->content->Document().url);
            read->isComplete = std::ranges::all_of(load->files->namedDomains, [&](const std::string& domain) {
                return domain == own || std::ranges::find(read->domains, domain) != read->domains.end();
            });
        });
    }
    AskWebPage([read, answer = std::move(answer), function](bool isFromWebPage) {
        if (!isFromWebPage) return answer({});
        if (!read->isComplete) NotImplemented_nid_no_patch((std::string(function) + ": a sheet that names a file of another domain").c_str());
        answer(read->domains);
    }, false);
}

void PageLoader::ClearLoadedDomains() {
    if (HasReadableWebPage()) postToWebPage([](PageLoader& loader) { loader.webPageClearDomains(); });
    else page.loadedSubresourceDomains.clear();
}

void PageLoader::webPageClearDomains() {
    page.loadedSubresourceDomains.clear();
    if (link->document && link->document->files) link->document->files->namedDomains.clear();
}

void PageLoader::webPageAddDomain(const Load& load, const WtfAbi::URL& url) {
    const auto domain = DomainOfAddress(url);
    auto& domains = page.loadedSubresourceDomains;
    if (domain != DomainOfAddress(load->content->Document().url) && std::ranges::find(domains, domain) == domains.end()) domains.push_back(domain);
}

void PageLoader::webPageRequestFile(const Load& load, DocumentFile request, SheetUse use) {
    const auto& document = load->content->Document();
    auto& files = *load->files;
    if (request.isUpgraded) ContentPolicy::UpgradeScheme(request.url);
    if (!webPageMayRequestFile(load, request, request.url, false)) return;
    if (!IsAllowedPort(request.url)) {
        if (ProgramBuiltBefore(kSdkVersion500)) webPageAddDomain(load, request.url);
        return;
    }
    const auto address = ParseURL(TextOf(request.url));
    webPageAddDomain(load, request.url);
    if (request.isRefused) return;
    const auto known = files.Find(WithoutFragment(address.text));
    const bool mayShare = known && (known->request.kind == request.kind || (known->isPreloaded && request.isPreload));
    const bool isShared = mayShare && (known->isPreloaded || SendsSignIns(known->request.crossOrigin) == SendsSignIns(request.crossOrigin));
    const bool hasOtherMode = isShared && known->request.kind != FileKind::Font && (known->request.crossOrigin == CrossOriginMode::None) != (request.crossOrigin == CrossOriginMode::None);
    if (isShared && !hasOtherMode) {
        if (request.isPreload) {
            known->isPreloaded = true;
            return;
        }
        if (ProgramWebKitVersion() == WebKitVersion::V616) known->request.isInactive = request.isInactive;
        webPageUseFile(load, known, std::move(use));
        return;
    }
    if (hasOtherMode && request.isPreload && known->isDone && !known->hasFailed && known->request.kind != FileKind::Raw) return;
    if (request.kind == FileKind::Image && !static_cast<const Preferences&>(*page.preferences).GetBool(u"LoadsImagesAutomatically")) return;
    const bool isData = address.scheme == "data";
    if (!isData && !IsOfNetwork(address) && !IsLocalFile(request.url)) return;
    const auto file = files.Add(std::move(request), WithoutFragment(address.text), hasOtherMode ? known.get() : nullptr);
    file->isCrossOrigin = !isData && !IsOwn(document, address.url);
    file->isUpToOtherOrigins = file->isCrossOrigin;
    file->isUpToOtherSites = file->isCrossOrigin && !IsOfSameSite(document, address);
    file->referrer = WtfAbi::MakeString(Dom::UnitsOf(ParseURL(WithoutSignIn(WithoutFragment(TextOf(document.url)))).url.impl));
    if (file->request.kind == FileKind::Sheet && !file->request.isPreload) file->uses.push_back(std::move(use));
    webPageStartFile(load, file);
}

void PageLoader::webPageUseFile(const Load& load, const File& file, SheetUse use) {
    file->holdsLoad = !file->isDone && !file->HasFirstPart();
    if (file->request.kind != FileKind::Sheet || file->hasFailed) return;
    if (file->isDone) webPageReadSheet(load, *file, std::move(use));
    else file->uses.push_back(std::move(use));
}

void PageLoader::webPageStartFile(const Load& load, const File& file) {
    const auto address = ParseURL(TextOf(file->request.url));
    if (IsOfNetwork(address)) {
        file->isTracked = true;
        webPageTellNetworkRequests();
        webPageQueueFile(load, file);
        return;
    }
    askNetworkProcess(stepOf(load, [load, file, isData = address.scheme == "data"](PageLoader& network) {
        std::optional<DataFile> content;
        if (isData) {
            content = ReadDataAddress(TextOf(file->request.url));
        } else if (auto local = ReadLocalFile(file->request.url, kPageLoad); !local.error) {
            content = DataFile{{200, static_cast<std::int64_t>(local.bytes.size()), {"Content-Type: " + MimeTypeOfLocalFile(file->request.url)}}, std::move(local.bytes)};
        }
        network.postToWebPage(stepOf(load, [load, file, content = std::move(content)](PageLoader& loader) {
            if (file->isDone) return;
            if (!content) return loader.webPageEndFile(load, file, true);
            loader.webPageReceiveFileResponse(load, file, content->response);
            if (!file->isDone && !content->bytes.empty()) loader.webPageReceiveFileData(load, file, content->bytes);
            if (!file->isDone) loader.webPageEndFile(load, file, false);
        }));
    }));
}

void PageLoader::webPageQueueFile(const Load& load, const File& file) {
    const auto address = ParseURL(TextOf(file->request.url));
    auto connection = address.scheme + "://" + address.host + ":" + std::to_string(address.port.value_or(0));
    auto start = [link = std::weak_ptr(link), waitingLoad = std::weak_ptr(load), waitingFile = std::weak_ptr(file)] {
        const auto target = link.lock();
        const auto currentLoad = waitingLoad.lock();
        const auto currentFile = waitingFile.lock();
        if (!target || !currentLoad || !currentFile || !target->page || currentFile->isDone) return;
        stepOf(currentLoad, [&](PageLoader& loader) { loader.networkStartFile(currentLoad, currentFile); })(*target->page->loader);
    };
    auto& queue = FileQueue::Shared();
    if (file->ticket) {
        file->ticket = queue.Move(file->ticket, std::move(connection), std::move(start));
        return;
    }
    const bool canWait = ProgramWebKitVersion() != WebKitVersion::V610 && (file->request.kind == FileKind::Image || file->request.kind == FileKind::Track || file->request.isInactive);
    file->ticket = queue.Add({load.get(), address.host, std::move(connection), canWait, std::move(start)});
}

void PageLoader::networkStartFile(const Load& load, const File& file) {
    const auto forward = [link = std::weak_ptr(link), waitingLoad = std::weak_ptr(load), waitingFile = std::weak_ptr(file)](const auto& receive) {
        const auto target = link.lock();
        const auto currentLoad = waitingLoad.lock();
        const auto currentFile = waitingFile.lock();
        if (!target || !currentLoad || !currentFile || !target->page || currentFile->isDone) return;
        const auto protectedPage = Retained<Page>::Share(target->page);
        stepOf(currentLoad, [&](PageLoader& loader) { receive(loader, currentLoad, currentFile); })(*protectedPage->loader);
    };
    NetworkTransfer::Client client;
    client.didReceiveResponse = [forward](HttpResponse response) {
        forward([&response](PageLoader& loader, const Load& currentLoad, const File& currentFile) { loader.networkReceiveFileResponse(currentLoad, currentFile, std::move(response)); });
    };
    client.didReceiveData = [forward](std::vector<std::uint8_t> bytes) {
        forward([&bytes](PageLoader& loader, const Load& currentLoad, const File& currentFile) {
            loader.postToWebPage(stepOf(currentLoad, [currentLoad, currentFile, received = std::move(bytes)](PageLoader& webPage) {
                if (!currentFile->isDone) webPage.webPageReceiveFileData(currentLoad, currentFile, received);
            }));
        });
    };
    client.didFinish = [forward](std::optional<LoadError> error) {
        forward([&error](PageLoader& loader, const Load& currentLoad, const File& currentFile) {
            loader.postToWebPage(stepOf(currentLoad, [currentLoad, currentFile, hasFailed = error.has_value()](PageLoader& webPage) {
                if (!currentFile->isDone) webPage.webPageEndFile(currentLoad, currentFile, hasFailed);
            }));
        });
    };
    const auto address = TextOf(file->request.url);
    file->referrer = ReferrerOfRequest(file->request.referrerPolicy, file->request.url, file->referrer);
    file->transfer = std::make_unique<NetworkTransfer>(NetworkRequest{WithoutSignIn(address), HeadersFor(page, *load, *file, userAgentOfPage()(address)), networkTimeout()}, std::move(client));
}

void PageLoader::networkReceiveFileResponse(const Load& load, const File& file, HttpResponse response) {
    const auto address = TextOf(file->request.url);
    StoreCookies(static_cast<WebsiteDataStore&>(*page.configuration->websiteDataStore).cookies, file->request.url, response);
    if (response.statusCode == 401 || response.statusCode == 407) {
        if (WithoutSignIn(address) != address) Stop("a file that asks for a sign-in with the name in its address");
        if (UsesSignIns(*file)) networkRequireNoChallenge("a file that asks for a sign-in");
    }
    postToWebPage(stepOf(load, [load, file, received = std::move(response)](PageLoader& loader) {
        if (!file->isDone) loader.webPageReceiveFileResponse(load, file, received);
    }));
}

void PageLoader::webPageReceiveFileResponse(const Load& load, const File& file, HttpResponse response) {
    if (response.IsRedirect()) return webPageRedirectFile(load, file, response);
    const auto& document = load->content->Document();
    const bool isSheet = file->request.kind == FileKind::Sheet;
    const bool usesAccessControl = file->request.crossOrigin != CrossOriginMode::None;
    const bool isRefused = file->isCrossOrigin && !(usesAccessControl ? PassesAccessCheck(document, *file, response) : PassesResourcePolicy(document, *file, response));
    if (response.HasEmptyLocation() || isRefused) return webPageEndFile(load, file, true);
    if (FailsWithErrorStatus(file->request.kind) && response.statusCode >= kFirstErrorStatus) {
        file->response = std::move(response);
        return webPageEndFile(load, file, true);
    }
    file->mimeType = response.MimeType();
    if (file->mimeType == "multipart/x-mixed-replace") {
        if (file->request.kind != FileKind::Image) return webPageEndFile(load, file, true);
        file->multipartEnd = BoundaryOf(response);
    }
    if (isSheet && !response.ContentEncoding().empty()) Stop("a sheet with the Content-Encoding \"" + response.ContentEncoding() + "\"");
    load->progress.Expect(file->identifier, response.expectedLength);
    file->response = std::move(response);
    if (file->transfer) file->transfer->Continue();
}

void PageLoader::webPageRedirectFile(const Load& load, const File& file, const HttpResponse& response) {
    file->transfer = nullptr;
    auto& document = load->content->Document();
    const auto previous = ParseURL(TextOf(file->request.url));
    auto target = ParseURL(EncodeUtf8(Latin1Text(response.Header("location"))), previous.url);
    if (target.isValid && Dom::PolicyOf(document).upgradesRequests) {
        ContentPolicy::UpgradeScheme(target.url);
        target = ParseURL(TextOf(target.url));
    }
    const bool wasCrossOrigin = file->isCrossOrigin;
    const bool usesAccessControl = file->request.crossOrigin != CrossOriginMode::None;
    const bool isUnsafeWithAccessControl = usesAccessControl && (!IsOfNetwork(target) || WithoutSignIn(target.text) != target.text);
    const bool failsAccessCheck = wasCrossOrigin && usesAccessControl && (isUnsafeWithAccessControl || !PassesAccessCheck(document, *file, response));
    if (failsAccessCheck || ++file->redirects > kMaximumRedirects) return webPageEndFile(load, file, true);

    const bool isNextCrossOrigin = file->hasOpaqueOrigin || !IsOwn(document, target.url);
    const bool isBlocked = !IsAllowedPort(target.url);
    file->isCancelled = !target.isValid || !webPageMayRequestFile(load, file->request, target.url, true) || (isNextCrossOrigin && isUnsafeWithAccessControl) ||
                        (isBlocked && ProgramWebKitVersion() != WebKitVersion::V610);
    if (file->isCancelled || isBlocked || !IsOfNetwork(target)) return webPageEndFile(load, file, true);

    file->isCrossOrigin = wasCrossOrigin || isNextCrossOrigin;
    const bool isSameServer = previous.scheme == target.scheme && previous.host == target.host && previous.port == target.port;
    if (wasCrossOrigin && !isSameServer) file->hasOpaqueOrigin = true;
    if (usesAccessControl && file->isCrossOrigin && (!wasCrossOrigin || !isSameServer)) file->hasLostMetadata = true;
    if (isNextCrossOrigin) file->isUpToOtherOrigins = true;
    if (isNextCrossOrigin && !IsOfSameSite(document, target)) file->isUpToOtherSites = true;
    if (const auto policy = RequestReferrerPolicyOf(response.Header("referrer-policy"))) file->request.referrerPolicy = *policy;
    webPageAddDomain(load, target.url);
    file->request.url = target.url;
    webPageQueueFile(load, file);
}

void PageLoader::webPageReceiveFileData(const Load& load, const File& file, const std::vector<std::uint8_t>& bytes) {
    if (file->request.kind == FileKind::Sheet) file->bytes.insert(file->bytes.end(), bytes.begin(), bytes.end());
    const bool startsHold = !file->untoldBytes && !bytes.empty() && file->request.kind == FileKind::Image;
    file->untoldBytes += bytes.size();
    const bool isToldAtOnce = file->request.kind == FileKind::Raw || file->request.kind == FileKind::Track;
    if (!file->multipartEnd.empty() || isToldAtOnce) webPageTellFileData(load, file);
    if (!file->multipartEnd.empty()) return webPageReceiveMultipartData(load, file, bytes);
    if (!startsHold) return;
    FireTimerOnMainRunLoop([link = std::weak_ptr(link), waitingLoad = std::weak_ptr(load), waitingFile = std::weak_ptr(file)] {
        const auto target = link.lock();
        const auto currentLoad = waitingLoad.lock();
        const auto currentFile = waitingFile.lock();
        if (!target || !currentLoad || !currentFile || !target->page) return;
        const auto protectedPage = Retained<Page>::Share(target->page);
        protectedPage->loader->postToWebPage([currentLoad, currentFile](PageLoader& webPage) {
            if (!currentFile->isDone) webPage.webPageTellFileData(currentLoad, currentFile);
        });
    }, kLongestHoldOfImageData);
}

void PageLoader::webPageTellFileData(const Load& load, const File& file) {
    const auto length = std::exchange(file->untoldBytes, 0);
    if (!length) return;
    load->progress.SetRequests(load->files->HeldBy());
    if (const auto progress = load->progress.Receive(file->identifier, length); progress && !load->files->isFinished) post([value = *progress](PageLoader& loader) { loader.didChangeProgress(value); });
}

void PageLoader::webPageReceiveMultipartData(const Load& load, const File& file, const std::vector<std::uint8_t>& bytes) {
    const auto& end = file->multipartEnd;
    auto& tail = file->multipartTail;
    tail.append(bytes.begin(), bytes.end());
    for (auto position = tail.find(end); position != std::string::npos; position = tail.find(end)) {
        tail.erase(0, position + end.size());
        ++file->multipartEnds;
    }
    tail.erase(0, tail.size() - std::min(tail.size(), end.size() - 1));
    if (!file->HasFirstPart() || !std::exchange(file->holdsLoad, false)) return;
    webPageCheckFiles(load);
}

void PageLoader::webPageEndFile(const Load& load, const File& file, bool hasFailed) {
    const bool wasTracked = file->isTracked;
    if (!hasFailed) webPageTellFileData(load, file);
    load->progress.Complete(file->identifier);
    file->hasFailed = hasFailed;
    auto uses = std::exchange(file->uses, {});
    load->files->End(file);
    for (auto& use : uses) {
        const bool isInactive = use.isInactive;
        const auto mayChangeStyle = use.mayChangeStyle;
        if (!hasFailed) webPageReadSheet(load, *file, std::move(use));
        if (!isInactive || *mayChangeStyle) load->files->hasNewStyle = true;
    }
    if (wasTracked) webPageTellNetworkRequests();
    webPageCheckFiles(load);
}

void PageLoader::webPageReadSheet(const Load& load, const PageFile& file, SheetUse use) {
    const auto& document = load->content->Document();
    const std::string_view content(reinterpret_cast<const char*>(file.bytes.data()), file.bytes.size());
    const bool isReadable = !file.isUpToOtherOrigins || file.request.crossOrigin != CrossOriginMode::None;
    const std::u16string_view integrity = Trimmed(use.integrity);
    if (!integrity.empty() && (!isReadable || !ContentPolicy::MatchesIntegrity({integrity.data(), static_cast<unsigned>(integrity.size()), false}, content))) return;
    if (content.empty() || !IsSheetTypeAllowed(document, file)) return;

    const auto& documentEncoding = load->content->KnownEncoding();
    const auto name = KnownNameOf(documentEncoding.decodedAs);
    const auto& given = file.request.charset;
    const auto decoded = DecodeSheet(file.bytes, file.response.Encoding(), !given.empty() ? given : name.empty() ? documentEncoding.name : std::u16string(name));
    if (!decoded.text) Stop("a sheet in the encoding \"" + EncodeUtf8(decoded.encoding) + "\"");
    use.parents.push_back(file.requestedAddress);
    use.parents.push_back(WithoutFragment(TextOf(file.request.url)));
    webPageReadSheetText(load, *decoded.text, file.request.url, decoded.encoding, use);
}

void PageLoader::webPageReadSheetText(const Load& load, const std::u16string& text, const WtfAbi::URL& base, const std::u16string& charset, const SheetUse& use) {
    const auto sheet = WtfAbi::MakeString(text);
    const auto named = FilesOfSheet(sheet);
    if (use.isInactive && !use.isAlternate && MayChangeStyle(sheet, load->content->Document())) *use.mayChangeStyle = true;
    if (named.mayImportMore) Stop("a sheet whose @import follows a rule that may not be valid");
    const auto* const encoding = QueryEncodingOf(charset);
    for (const auto& address : named.imports) {
        DocumentFile request{FileKind::Sheet, Dom::ParseUrl(base, WtfAbi::MakeString(address), encoding)};
        const auto name = WithoutFragment(TextOf(request.url));
        if (std::ranges::find(use.parents, name) != use.parents.end()) continue;
        request.referrerPolicy = load->files->finder.ReferrerPolicy();
        request.charset = charset;
        request.isUpgraded = Dom::PolicyOf(load->content->Document()).upgradesRequests;
        webPageRequestFile(load, std::move(request), {use.parents, {}, use.owner, use.isInactive, use.isAlternate, use.mayChangeStyle});
    }
    for (const auto& address : named.others) {
        if (const auto url = Dom::ParseUrl(base, WtfAbi::MakeString(address), encoding); Dom::IsValid(url)) load->files->namedDomains.push_back(DomainOfAddress(url));
    }
}

void PageLoader::webPageCheckFiles(const Load& load) {
    auto& files = *load->files;
    if (files.isFinished || (!files.isDocumentRead && !files.documentError)) return;
    const auto showLayout = [&] {
        if (!std::exchange(files.hasShownLayout, true)) webPageShowFirstLayout(load);
    };
    if (files.isDocumentRead && !files.hasShownLayout && std::exchange(files.hasNewStyle, false) && !files.HoldsLayout(load->content->Document(), false)) {
        showLayout();
        FileQueue::Shared().Release(load.get());
    }
    if (files.HeldBy()) return;
    if (files.isDocumentRead) showLayout();
    FileQueue::Shared().Release(load.get());
    files.isFinished = true;
    if (!files.documentError) return webPageFinishLoad(load);
    webPageRestorePageScaleFactor(*load);
    post(&PageLoader::didFinishProgress);
    post([load](PageLoader& loader) { loader.didFailLoad(load, *load->files->documentError); });
}

void PageLoader::webPageLeaveOpenLoad(const Load& load, DocumentLoad& next) {
    auto& files = *load->files;
    const bool wasTracked = files.HasTrackedFile();
    files.isFinished = true;
    files.Close();
    if (wasTracked) webPageTellNetworkRequests();
    next.progress.ContinueFrom(load->progress, !files.hasShownLayout);
}

void PageLoader::webPageCancelFiles(const Load& load) {
    if (!load || !load->files) return;
    auto& files = *load->files;
    const bool wasTracked = files.HasTrackedFile();
    files.Close();
    if (wasTracked) webPageTellNetworkRequests();
    if (std::exchange(files.isFinished, true)) return;
    webPageRestorePageScaleFactor(*load);
    post(&PageLoader::didFinishProgress);
    post([load](PageLoader& loader) { loader.didFailLoad(load, CancelledError()); });
    if (files.isDocumentRead && !files.hasShownLayout) webPageShowFirstLayout(load);
}

}  // namespace NKWebKit
