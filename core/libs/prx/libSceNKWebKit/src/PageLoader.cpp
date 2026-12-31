// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebPageProxy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebFrameProxy.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebProcessPool.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/FrameLoader.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/DocumentLoader.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebProcessProxy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/WebProcess/WebCoreSupport/WebLocalFrameLoaderClient.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/PolicyChecker.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/RegistrableDomain.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from WebKit/WebKit/Source/WebCore/loader/HistoryController.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Intel Corporation. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2010, 2011 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2010-2023 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2006-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008 Alp Toker <alp@atoker.com>
 * Copyright (C) Research In Motion Limited 2009. All rights reserved.
 * Copyright (C) 2011 Kris Jordan <krisjordan@gmail.com>
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 * Copyright (C) 2006-2022 Apple Inc. All rights reserved.
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
 * Copyright (C) 2010-2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2006-2018 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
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
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */
/*
 * Copyright (C) 2006, 2007, 2008, 2009 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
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

#include "prx/libSceNKWebKit/src/PageLoader.hpp"

#include "prx/libSceNKWebKit/include/MimeExports.hpp"
#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/FirstError.hpp"
#include "prx/libSceNKWebKit/src/HistoryItemAbi.hpp"
#include "prx/libSceNKWebKit/src/LocalFile.hpp"
#include "prx/libSceNKWebKit/src/NavigationData.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/src/SessionState.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"
#include "prx/libSceNKWebKit/src/WtfObjectIdentifier.hpp"
#include "prx/libSceNKWebKit/src/WtfRunLoopAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr std::size_t kMaximumTitleLength = 1000;
constexpr const char* kPageLoad = "NKWebKit page load";
constexpr int kStatusOfFile = 200;
constexpr const char* kRootDirectory = "file:///";
constexpr std::uint32_t kTerminationRequestedByClient = 2;
constexpr std::uint32_t kNavigationTypeBackForward = 2;
constexpr std::uint32_t kNavigationTypeReload = 3;
constexpr std::uint32_t kNavigationTypeFormResubmitted = 4;
constexpr std::uint32_t kNavigationTypeOther = 5;
constexpr std::uint32_t kSameDocumentNavigationStatePop = 3;
constexpr std::int32_t kNoMouseButton = -2;
constexpr std::size_t kMaximumLoggedDelta = 10;

enum FrameState : std::uint32_t { kFrameProvisional = 0, kFrameCommitted = 1, kFrameFinished = 2 };

std::uint64_t NextFrameIdentifier() {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}

std::int32_t NextProcessIdentifier() {
    static std::atomic<std::int32_t> next{1000};
    return next++;
}

constexpr std::string_view kSiteOfNoHost = "nullOrigin";

void RequireEncoding(const DocumentLoad& load, const char* caller) {
    const bool isDecided = load.source.isComplete || !load.content.decoded.isReadAtEnd;
    if (load.source.isMarkup && isDecided) RequireEncoding(load.content.decoded, load.settings, caller);
}

void RequireShownType(const DocumentLoad& load) {
    if (load.mimeType != "text/html" && load.mimeType != "text/plain")
        NotImplemented_nid_no_patch((std::string(kPageLoad) + ": the MIME type \"" + load.mimeType + "\"").c_str());
}

std::string WithoutHost(const RequestURL& url) {
    constexpr std::string_view start = "file://";
    return url.host.empty() ? url.text : std::string(start) + url.text.substr(url.text.find('/', start.size()));
}

bool CanShow(const std::string& mimeType) {
    if (mimeType == "application/octet-stream") return false;
    const WtfAbi::String text = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(mimeType.c_str()));
    return _ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE(text);
}

std::u16string Hexadecimal(std::int32_t number) {
    char digits[9];
    std::snprintf(digits, sizeof(digits), "%08X", static_cast<unsigned>(number));
    return std::u16string(digits, digits + 8);
}

std::u16string TextOfErrorPage(const LoadError& reason) {
    return u"<HTML><HEAD><TITLE>Network Error</TITLE></HEAD><STYLE TYPE=\"text/css\">body { color: #888888; }</STYLE><BODY><P>ERROR: 0x" + Hexadecimal(reason.code)
        + u"<BR>SSLError: 0x00000000<BR>" + reason.description + u"<BR></P></BODY></HTML>";
}

DocumentSource ErrorPageOf(const LoadError& reason, const RequestURL& address) {
    const auto text = TextOfErrorPage(reason);
    const bool isLatin1 = std::ranges::all_of(text, [](char16_t character) { return character <= 0xff; });
    DocumentSource source{{}, isLatin1 ? u"UTF-8" : u"UTF-16", address.url, true, {}};
    if (ProgramWebKitVersion() == WebKitVersion::V610) source.encoding.clear();
    for (const auto character : text) {
        source.bytes.push_back(static_cast<std::uint8_t>(character));
        if (!isLatin1) source.bytes.push_back(static_cast<std::uint8_t>(character >> 8));
    }
    return source;
}

RequestURL OriginOf(const RequestURL& url) {
    return url.scheme == "blob" ? ParseURL(url.text.substr(url.text.find(':') + 1)) : url;
}

bool IsBlobOf(const RequestURL& blob, const RequestURL& document) {
    if (blob.scheme != "blob") return false;
    const auto creator = OriginOf(blob);
    const auto reader = OriginOf(document);
    return !creator.host.empty() && creator.scheme == reader.scheme && creator.host == reader.host && creator.port == reader.port;
}

std::string SiteOf(const RequestURL& url) {
    if (url.host.empty()) return std::string(kSiteOfNoHost);
    const WtfAbi::String host = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(url.host.c_str()));
    const WtfAbi::String domain = _ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&host);
    const auto site = Text(WtfAbi::ViewOf(domain.impl));
    return site.empty() ? url.host : site;
}

bool IsOfSite(const RequestURL& url, std::string_view site) {
    if (url.host.empty()) return site.empty() || site == kSiteOfNoHost;
    if (!url.host.ends_with(site)) return false;
    return url.host.size() == site.size() || url.host[url.host.size() - site.size() - 1] == '.';
}

void NoteSite(WebProcess& process, const RequestURL& url) {
    if (url.scheme == "about") return;
    auto site = IsOfNetwork(url) ? SiteOf(url) : std::string();
    if (process.site && *process.site != site) site.clear();
    process.site = std::move(site);
}

bool EqualsLetters(std::string_view text, std::string_view lowercaseLetters) {
    return WtfAbi::EqualLettersIgnoringASCIICase({text.data(), static_cast<unsigned>(text.size()), true}, lowercaseLetters);
}

void LeavePage(const DocumentLoad& load) {
    if (load.content.document) Dom::LeavePage(*load.content.document);
}

void Drop(std::shared_ptr<DocumentLoad>& load) {
    if (load) LeavePage(*load);
    load = nullptr;
}

std::shared_ptr<DocumentLoad> MakeLoad() {
    return {new DocumentLoad, [](DocumentLoad* load) {
        EnsureOnMainRunLoop([load] {
            LeavePage(*load);
            delete load;
        });
    }};
}

std::shared_ptr<DocumentLoad> LoadOf(const RequestURL& address) {
    const auto load = MakeLoad();
    load->readsAddress = true;
    load->readsFile = IsLocalFile(address.url);
    load->usesNetwork = IsOfNetwork(address);
    load->url = address.text;
    load->requestURL = address.text;
    return load;
}

std::shared_ptr<DocumentLoad> LoadOfItem(const Retained<BackForwardListItem>& item, Retained<Navigation> navigation) {
    auto load = LoadOf(ParseURL(item->Address().value_or(std::string())));
    load->type = LoadType::BackForward;
    load->targetItem = item;
    load->externalAddresses = static_cast<ExternalAddresses>(item->state.externalURLsPolicy);
    load->fields.form = FormOfItem(item->state.mainFrame);
    load->looksForCachedAnswer = load->fields.form.IsPost();
    load->navigation = std::move(navigation);
    return load;
}

void ReadAddress(DocumentLoad& load) {
    const auto address = ParseURL(load.url.empty() ? "about:blank" : load.url);
    load.source.url = ParseURL(load.readsFile ? WithoutHost(address) : address.text).url;
    if (load.readsFile) {
        load.mimeType = MimeTypeOfLocalFile(load.source.url);
        load.response = {kStatusOfFile, 0, {}};
    } else if (address.scheme == "about") {
        load.mimeType = "text/html";
        if (ProgramWebKitVersion() != WebKitVersion::V610) load.source.encoding = u"UTF-8";
    }
}

void RequireReadableScheme(const DocumentLoad& load, const RequestURL& address, const char* function) {
    if (address.isValid && !load.readsFile && !load.usesNetwork && address.scheme != "about")
        NotImplemented_nid_no_patch((std::string(function) + ": an address with the scheme \"" + address.scheme + "\"").c_str());
}

void StartItem(SessionItem& item, const DocumentLoad& load) {
    item.title = {};
    item.externalURLsPolicy = static_cast<std::uint8_t>(load.externalAddresses);
    item.mainFrame.url = SessionTextOfAddress(load.IsAlternate() ? *load.unreachableURL : load.requestURL);
    item.mainFrame.originalURL = SessionTextOfAddress(load.IsAlternate() ? *load.unreachableURL : load.url.empty() ? load.requestURL : load.url);
    item.mainFrame.target = {};
    item.mainFrame.documentState.clear();
    item.mainFrame.stateObject.reset();
    item.mainFrame.children.clear();
    item.stateObject.reset();
    item.stateObjectBuffers.clear();
    item.mainFrame.itemSequenceNumber = WebCoreAbi::GenerateSequenceNumber();
    item.mainFrame.documentSequenceNumber = WebCoreAbi::GenerateSequenceNumber();
}

bool HasSameDocuments(const SessionFrame& frame, const SessionFrame& other) {
    if (frame.documentSequenceNumber != other.documentSequenceNumber || frame.children.size() != other.children.size()) return false;
    return std::ranges::all_of(frame.children, [&other](const SessionFrame& child) {
        const auto same = std::ranges::find(other.children, child.documentSequenceNumber, &SessionFrame::documentSequenceNumber);
        return same != other.children.end() && HasSameDocuments(child, *same);
    });
}

std::string_view WithoutFragment(std::string_view url) {
    return url.substr(0, url.find('#'));
}

bool ShowsSameDocument(const SessionFrame& frame, const SessionFrame& shown) {
    if (frame.stateObject || shown.stateObject) return frame.documentSequenceNumber == shown.documentSequenceNumber;
    return HasSameDocuments(frame, shown);
}

Retained<URL> UnreachableURLOf(const DocumentLoad& load) {
    return load.unreachableURL ? Make<URL>(*load.unreachableURL) : nullptr;
}

void SetUnreachableURL(Frame& frame, Retained<URL> unreachableURL) {
    frame.lastUnreachableURL = std::exchange(frame.unreachableURL, std::move(unreachableURL));
}

ProcessPool& PoolOf(const Page& page) {
    return static_cast<ProcessPool&>(page.loader->Context());
}

Preferences& PreferencesOf(const Page& page) {
    return static_cast<Preferences&>(*page.preferences);
}

void DidFinishLaunching(ProcessPool& pool, WebProcess& process) {
    if (!process.running) return;
    process.identifier = NextProcessIdentifier();
    if (!std::exchange(pool.visitedLinksPopulated, true)) {
        const auto client = pool.historyClient;
        if (client.populateVisitedLinks) client.populateVisitedLinks(&pool, client.base.clientInfo);
    }
    const auto client = pool.connectionClient;
    if (client.didCreateConnection) client.didCreateConnection(&pool, process.connection.Get(), client.base.clientInfo);
}

void RequireDefaultTextEncoding(const Page& page, const char* function) {
    if (page.customTextEncodingName && !page.customTextEncodingName->empty())
        NotImplemented_nid_no_patch((std::string(function) + ": a custom text encoding").c_str());
}

void AskForInitializationUserData(const ProcessPool& pool) {
    const auto client = pool.injectedBundleClient;
    if (!client.getInjectedBundleInitializationUserData) return;
    const auto* userData = client.getInjectedBundleInitializationUserData(&pool, client.base.clientInfo);
    if (userData) WKRelease(userData);
}

bool HasStyleSheets(const Object* userContent) {
    return userContent && !static_cast<const UserContentController*>(userContent)->userStyleSheets.empty();
}

void ThrowOnMainRunLoop(const FirstError& error) {
    if (error) DispatchOnMainRunLoop([error] { error.Throw(); });
}

std::shared_ptr<WebCoreAbi::Settings> MakeSettings() {
    return {WebCoreAbi::CreateSettings().release(), [](WebCoreAbi::Settings* settings) { EnsureOnMainRunLoop([settings] { WebCoreAbi::SettingsRelease()(settings); }); }};
}

void ReadContent(DocumentLoad& load, const char* function) {
    LeavePage(load);
    load.content = ReadDocument(load.source, load.settings, load.pageSettings ? &load.pageSettings->Started() : nullptr, function);
}

template <typename TAccess>
auto Locked(std::mutex& mutex, TAccess access) {
    const std::lock_guard lock(mutex);
    return access();
}

void Read(DocumentLoad& load, const std::string& address, const char* function) {
    load.source.url = ParseURL(address).url;
    ReadContent(load, function);
    if (!load.content.decoded.usesDefaultEncoding) RequireEncoding(load, function);
}

void InsertInOrder(std::deque<NumberedMessage>& messages, NumberedMessage message) {
    const auto later = std::ranges::upper_bound(messages, message.number, {}, &NumberedMessage::number);
    messages.insert(later, std::move(message));
}

bool HasEnded(const std::weak_ptr<WebProcess>& process) {
    const auto existing = process.lock();
    return !existing || !existing->running;
}

bool IsSameProcess(const std::weak_ptr<WebProcess>& first, const std::weak_ptr<WebProcess>& second) {
    return !first.owner_before(second) && !second.owner_before(first);
}

}  // namespace

bool WebProcess::MustWait(std::uint64_t message) const {
    return synchronousMessages != 0 || (!waitingMessages.empty() && waitingMessages.front().number < message);
}

void WebProcess::DidAnswerSynchronousMessage() {
    --synchronousMessages;
    FirstError error;
    while (synchronousMessages == 0 && !waitingMessages.empty()) {
        const auto message = std::move(waitingMessages.front());
        waitingMessages.pop_front();
        error.Keep(message.deliver);
    }
    error.Throw();
}

WebProcess::~WebProcess() {
    FirstError error;
    error.Keep([this] { AnswerOpenQuestions(); });
    ThrowOnMainRunLoop(error);
}

void WebProcess::Join(Page& page) {
    const std::lock_guard lock(questionsMutex);
    pages.push_back(&page);
}

void WebProcess::Leave(Page& page) {
    const std::lock_guard lock(questionsMutex);
    std::erase(pages, &page);
}

bool WebProcess::IsReadable() const {
    const std::lock_guard lock(questionsMutex);
    return running && !pages.empty();
}

std::optional<std::uint64_t> WebProcess::Ask(Answer& answer) {
    const std::lock_guard lock(questionsMutex);
    if (!running) return std::nullopt;
    openQuestions.emplace(++lastQuestion, std::move(answer));
    return lastQuestion;
}

void WebProcess::AnswerQuestion(std::uint64_t question) {
    if (!running) return;
    if (const auto asked = Locked(questionsMutex, [&] { return openQuestions.extract(question); })) asked.mapped()(true);
}

void WebProcess::End() {
    Locked(questionsMutex, [this] { running = false; });
    if (identifier != 0) AnswerOpenQuestions();
}

void WebProcess::AnswerOpenQuestions() {
    const auto questions = Locked(questionsMutex, [this] { return std::exchange(openQuestions, {}); });
    FirstError error;
    for (const auto& question : questions) error.Keep([&question] { question.second(false); });
    error.Throw();
}

WebCoreAbi::Settings& LaunchSettings::Started() {
    if (!settings) settings = MakeSettings();
    if (const auto apply = std::exchange(start, nullptr)) apply(*settings);
    return *settings;
}

void PageLoader::Link::Show(Load load) {
    if (document) LeavePage(*document);
    document = std::move(load);
}

void PageLoader::Link::ForgetDocuments() {
    Show(nullptr);
    if (!page) return;
    Drop(page->loader->policyLoad);
    Drop(page->loader->provisionalLoad);
    page->loader->arrivingLoad = nullptr;
    page->loader->loadWithWaitingTitle = nullptr;
}

void PageLoader::Link::Dispatch(std::shared_ptr<Link> link, std::function<void()> message) {
    DispatchOnMainRunLoop([link = std::move(link), message = std::move(message)] { link->Receive(message); });
}

void PageLoader::Link::Receive(std::function<void()> message) {
    static std::uint64_t lastMessage = 0;
    heldMessages.push_back({++lastMessage, std::move(message)});
    DeliverHeldMessage();
}

void PageLoader::Link::DeliverHeldMessage() {
    if (messageHolds || heldMessages.empty()) return;
    const auto message = std::move(heldMessages.front());
    heldMessages.pop_front();
    deliveredMessage = message.number;
    message.deliver();
}

void PageLoader::Link::Release(const std::shared_ptr<Link>& link) {
    if (!--link->messageHolds) DispatchDeliveries(link);
}

void PageLoader::Link::DispatchDeliveries(const std::shared_ptr<Link>& link) {
    for (; link->pendingDeliveries < link->heldMessages.size(); ++link->pendingDeliveries) {
        DispatchOnMainRunLoop([link] {
            --link->pendingDeliveries;
            link->DeliverHeldMessage();
        });
    }
}

void PageLoader::Link::DeliverToWebProcess(const std::shared_ptr<Link>& link, const std::weak_ptr<WebProcess>& receiver, const std::function<void()>& message) {
    const auto receiving = receiver.lock();
    const auto number = link->deliveredMessage;
    if (HasEnded(receiver) || !receiving->MustWait(number)) return message();
    InsertInOrder(receiving->waitingMessages, {number, [link, receiver, message, number] {
        auto& held = link->heldMessages;
        if (!HasEnded(receiver) && (link->messageHolds || (!held.empty() && held.front().number < number))) {
            InsertInOrder(held, {number, [link, receiver, message] { DeliverToWebProcess(link, receiver, message); }});
            if (!link->messageHolds) DispatchDeliveries(link);
            return;
        }
        link->deliveredMessage = number;
        message();
    }});
}

void PageLoader::Link::RunAfterEarlierMessagesOf(const std::shared_ptr<Link>& other, const std::shared_ptr<Link>& link, const std::weak_ptr<WebProcess>& receiver, std::function<void()> task) {
    const auto number = link->deliveredMessage;
    const auto& waiting = other->heldMessages;
    if (HasEnded(receiver) || waiting.empty() || waiting.front().number > number) return task();
    ++link->messageHolds;
    const auto finish = [link, task = std::move(task)] {
        Release(link);
        task();
        while (!link->messageHolds && !link->heldMessages.empty()) link->DeliverHeldMessage();
    };
    InsertInOrder(other->heldMessages, {number, [other, receiver, finish] { DeliverToWebProcess(other, receiver, finish); }});
    if (!other->messageHolds) DispatchDeliveries(other);
}

void PageLoader::Link::Present() {
    if (!presentationCallback) return;
    const bool canAskAgainInside = ProgramWebKitVersion() == WebKitVersion::V616;
    const auto [callback, context] = *presentationCallback;
    if (canAskAgainInside) presentationCallback.reset();
    callback(nullptr, context);
    if (!canAskAgainInside) presentationCallback.reset();
}

bool PageLoader::Link::CanPresent(const std::weak_ptr<WebProcess>& asked) const {
    return page && !page->isClosed && !HasEnded(asked);
}

void PageLoader::Link::EndPresentation() {
    if (ProgramWebKitVersion() == WebKitVersion::V616) Present();
    else presentationCallback.reset();
}

PageLoader::MessageHold::MessageHold(std::vector<std::shared_ptr<Link>> links) : links(std::move(links)) {
    if (_ZN3WTF13isMainRunLoopEv()) return;
    DispatchOnMainRunLoop([links = this->links] {
        for (const auto& link : links) ++link->messageHolds;
    });
}

PageLoader::MessageHold::~MessageHold() noexcept(false) {
    if (_ZN3WTF13isMainRunLoopEv()) return;
    DispatchOnMainRunLoop([links = std::move(links)] {
        for (const auto& link : links) Link::Release(link);
    });
}

PageLoader::PageLoader(Page& page, std::shared_ptr<WebProcess> process)
    : page(page), pageLoadState(page), process(std::move(process)), isAttachedToProcess(this->process->running), link(std::make_shared<Link>(&page)) {
    this->process->Join(page);
    static_cast<PageGroup&>(*page.configuration->pageGroup).pages.push_back(&page);
    page.preferences = page.configuration->preferences;
    PreferencesOf(page).AddPage(*this);
    page.inspector = Make<Inspector>();
    page.inspector->page = &page;
    if (page.backForwardList) static_cast<BackForwardList&>(*page.backForwardList).page = &page;
}

PageLoader::~PageLoader() {
    link->page = nullptr;
    pageLoadState.SetClient({});
    if (activeListener) activeListener->completionHandler = nullptr;
    activeListener = nullptr;
    FirstError error;
    if (!page.isClosed) error.Keep([this] { Close(); });
    PreferencesOf(page).RemovePage(*this);
    std::erase(static_cast<PageGroup&>(*page.configuration->pageGroup).pages, &page);
    replaceProcess(std::make_shared<WebProcess>());
    ThrowOnMainRunLoop(error);
}

PageLoader& PageLoader::Of(const void* pageRef, const char* function) {
    auto* page = Cast<Page>(pageRef, function);
    if (!page->loader) throw std::invalid_argument(std::string(function) + ": a page that no view created");
    return *page->loader;
}

PageLoader& PageLoader::OfMutable(const void* pageRef, const char* function) {
    MutablePage(pageRef, function);
    return Of(pageRef, function);
}

void PageLoader::InitializeWebPage() {
    if (!hasRunningProcess()) return;
    startSettings();
    post([isFocused = page.view && page.view->isFocused, defaultEncoding = documentSettings().defaultEncoding](PageLoader& loader) {
        loader.didCreateMainFrame(isFocused, defaultEncoding);
    });
}

void PageLoader::SetPreferences(Retained<Object> preferences) {
    if (page.preferences.Get() == preferences.Get()) return;
    PreferencesOf(page).RemovePage(*this);
    page.preferences = std::move(preferences);
    PreferencesOf(page).AddPage(*this);
    PreferencesDidChange();
}

void PageLoader::PreferencesDidChange() {
    changeSettings([preferences = PreferencesOf(page).ExactCopy(), supportsAsyncScrolling = supportsAsyncScrolling](WebCoreAbi::Settings& changed) {
        WebCoreAbi::ApplyPreferences(changed, *preferences, supportsAsyncScrolling);
    });
}

void PageLoader::BackgroundExtendsBeyondPageDidChange() {
    changeSettings([extends = page.backgroundExtendsBeyondPage](WebCoreAbi::Settings& changed) { changed.values.backgroundShouldExtendBeyondPage = extends; });
}

void PageLoader::UseFixedLayoutDidChange() {
    changeSettings([isFixed = page.useFixedLayout](WebCoreAbi::Settings& changed) { changed.values.fixedElementsLayoutRelativeToFrame = isFixed; });
}

void PageLoader::LoadData(const std::vector<std::uint8_t>& data, const std::string& mimeType, const std::optional<std::u16string>& encoding, std::string baseURL, const char* function) {
    if (page.isClosed) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    if (baseURL.empty()) baseURL = "about:blank";
    const auto load = loadOfData(data, mimeType, encoding, baseURL, function);
    readBeforeStart(*load, baseURL, function);

    const MessageHold hold({link});
    if (!hasRunningProcess()) launchProcess(function);
    const auto start = startOf(load, baseURL, function);
    load->navigation = Make<Navigation>(++lastNavigationID);
    assumeReadAccess(baseURL);

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({lastNavigationID, std::move(baseURL)});
    postToWebPage(start);
}

void PageLoader::LoadAlternateHTML(const std::vector<std::uint8_t>& data, const std::optional<std::u16string>& encoding, std::string baseURL, const std::optional<std::string>& unreachableURL, const char* function) {
    if (page.isClosed || isLoadingAlternateHTMLForFailedLoad) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    if (baseURL.empty()) baseURL = "about:blank";
    const auto load = loadOfData(data, "text/html", encoding, baseURL, function);
    readBeforeStart(*load, baseURL, function);
    const auto unreachable = unreachableURL ? std::optional(ParseURL(*unreachableURL).text) : std::nullopt;
    if (unreachable && !unreachable->empty()) load->unreachableURL = unreachable;

    load->failedURL = failingURL;
    const MessageHold hold({link});
    isLoadingAlternateHTMLForFailedLoad = isHandlingFailedLoad;
    if (!hasRunningProcess()) launchProcess(function);
    assumeReadAccess(baseURL);
    if (unreachable) assumeReadAccess(*unreachable);
    const auto start = startOf(load, baseURL, function);

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({0, unreachable});
    pageLoadState.SetUnreachableURL(unreachable);
    EnsureOnMainRunLoop([link = link, unreachable] {
        if (link->page && link->page->mainFrame) SetUnreachableURL(*link->page->mainFrame, unreachable ? Make<URL>(*unreachable) : nullptr);
    });
    postToWebPageByWayOfNetworkProcess(start);
}

void PageLoader::LoadURL(const std::string& address, ExternalAddresses externalAddresses, const char* function) {
    if (page.isClosed) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    RequireDefaultTextEncoding(page, function);
    const auto request = ParseURL(address);
    if (request.text.empty()) NotImplemented_nid_no_patch((std::string(function) + ": an empty address").c_str());
    const auto load = LoadOf(request);
    RequireReadableScheme(*load, request, function);
    const MessageHold hold({link});
    if (!hasRunningProcess()) launchProcess(function);
    load->pageSettings = settings;
    load->externalAddresses = externalAddresses;
    load->navigation = Make<Navigation>(++lastNavigationID);
    if (load->readsFile) assumeReadAccessForFile(load->url, pageLoadState.ResourceDirectory());

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({lastNavigationID, load->url});
    postToWebPage([load](PageLoader& loader) { loader.webPageLoad(load); });
}

void PageLoader::LoadFile(const std::string& address, const std::optional<std::string>& resourceDirectory, const char* function) {
    if (page.isClosed) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    RequireDefaultTextEncoding(page, function);
    const MessageHold hold({link});
    if (!hasRunningProcess()) launchProcess(function);

    const auto file = ParseURL(address);
    const auto directory = ParseURL(resourceDirectory.value_or(kRootDirectory));
    if (!IsLocalFile(file.url) || !IsLocalFile(directory.url)) return;

    const auto load = LoadOf(file);
    load->pageSettings = settings;
    load->navigation = Make<Navigation>(++lastNavigationID);
    assumeReadAccess(directory.text);

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({lastNavigationID, address}, directory.text);
    postToWebPage([load](PageLoader& loader) { loader.webPageLoad(load); });
}

void PageLoader::GoToItem(const Retained<BackForwardListItem>& item, const char* function) {
    if (page.isClosed) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    const MessageHold hold({link});
    auto& list = static_cast<BackForwardList&>(*page.backForwardList);
    if (!hasRunningProcess()) {
        launchProcess(function);
        if (list.ItemFromCurrent(0).Get() != item.Get()) list.GoToItem(item);
        if (page.isClosed) return;
    }
    const auto current = list.ItemFromCurrent(0);
    if (!current) GuestFault_nid_no_patch(function);
    const auto load = LoadOfItem(item, current.Get() != item.Get() ? Make<Navigation>(++lastNavigationID) : nullptr);

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({load->navigation ? load->navigation->navigationID : 0, item->Address()});
    postLoadOfItem(load);
}

void PageLoader::Reload(LoadType type, const char* function) {
    const auto protectedPage = Retained<Page>::Share(&page);
    if (!page.isClosed) RequireDefaultTextEncoding(page, function);
    const MessageHold hold({link});
    const auto address = currentURL();
    if (IsLocalFile(ParseURL(address).url)) assumeReadAccessForFile(address, currentResourceDirectory());
    FirstError error;
    if (!hasRunningProcess()) {
        if (page.isClosed) return;
        launchProcess(function);
        if (page.isClosed) return;
        const auto item = static_cast<const BackForwardList&>(*page.backForwardList).ItemFromCurrent(0);
        if (!item) return;
        const auto load = LoadOfItem(item, Make<Navigation>(++lastNavigationID));
        error.Keep([&] { setPendingReload(load->navigation->navigationID, currentURL()); });
        postLoadOfItem(load);
        error.Throw();
        return;
    }

    const auto item = static_cast<const BackForwardList&>(*page.backForwardList).ItemFromCurrent(0);
    const auto navigation = Make<Navigation>(++lastNavigationID);
    error.Keep([&] { setPendingReload(navigation->navigationID, address); });
    postToWebPage([navigation, item, type](PageLoader& loader) { loader.webPageReload(navigation, item, type); });
    error.Throw();
}

void PageLoader::setPendingReload(std::uint64_t navigationID, const std::string& address) {
    if (address.empty()) return;
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({navigationID, address});
}

void PageLoader::postLoadOfItem(const Load& load) {
    load->pageSettings = settings;
    const bool isKnownToWebProcess = std::ranges::any_of(process->pages, [&load](const Page* other) {
        return static_cast<const BackForwardList&>(*other->backForwardList).Contains(*load->targetItem);
    });
    if (isKnownToWebProcess) postToWebPage([load](PageLoader& loader) { loader.webPageGoToItem(load); });
}

PageLoader::Load PageLoader::loadOfData(const std::vector<std::uint8_t>& data, const std::string& mimeType, const std::optional<std::u16string>& encoding, const std::string& baseURL, const char* function) const {
    const auto request = ParseURL(baseURL);
    if (request.scheme == "javascript") NotImplemented_nid_no_patch((std::string(function) + ": a javascript base address").c_str());
    const bool isMarkup = EqualsLetters(mimeType, "text/html");
    if (!isMarkup && !EqualsLetters(mimeType, "text/plain"))
        NotImplemented_nid_no_patch((std::string(function) + ": the MIME type \"" + mimeType + "\"").c_str());
    RequireDefaultTextEncoding(page, function);

    auto load = MakeLoad();
    load->url = request.text;
    load->requestURL = request.text;
    load->mimeType = mimeType;
    load->source = {data, encoding ? *encoding : std::u16string(), {}, isMarkup, std::u16string(mimeType.begin(), mimeType.end())};
    load->settings = documentSettings();
    load->usesNetwork = IsOfNetwork(request);
    return load;
}

void PageLoader::readBeforeStart(DocumentLoad& load, const std::string& address, const char* function) {
    if (!_ZN3WTF13isMainRunLoopEv()) return;
    if (!hasRunningProcess()) startSettings();
    load.pageSettings = settings;
    Read(load, address, function);
}

PageLoader::Message PageLoader::startOf(const Load& load, const std::string& address, const char* function) const {
    const bool isRead = _ZN3WTF13isMainRunLoopEv() && load->pageSettings == settings;
    load->pageSettings = settings;
    return [load, address, function, isRead](PageLoader& loader) {
        if (!isRead) Read(*load, address, function);
        loader.webPageLoad(load);
    };
}

void PageLoader::StopLoading() {
    if (!hasRunningProcess()) return;
    postToWebPage([](PageLoader& loader) {
        loader.webPageStopLoading([](PageLoader& stopped) { stopped.webPageLoadType = LoadType::Standard; });
    });
}

void PageLoader::CallAfterNextPresentationUpdate(WKPagePostPresentationUpdateFunction callback, void* context) {
    if (!hasRunningProcess()) {
        const auto error = ProgramWebKitVersion() == WebKitVersion::V616 ? nullptr : Make<Error>(u"", 0, u"", "");
        return callback(error.Get(), context);
    }
    runInOrder([link = link, asked = currentProcess(), callback, context] {
        const bool isLate = link->presentationCallback && !IsSameProcess(link->presentingProcess, asked) && !link->CanPresent(asked);
        if (!isLate) {
            link->presentationCallback.emplace(callback, context);
            link->presentingProcess = asked;
            if (!link->CanPresent(asked)) return link->EndPresentation();
        }
        if (!isLate || link->presentationIsDue) {
            link->presentationIsDue = false;
            FireTimerOnMainRunLoop([link, timer = ++link->lastPresentationTimer] {
                if (link->lastPresentationTimer != timer || !link->CanPresent(link->presentingProcess)) return;
                if (link->waitingTasks) {
                    link->presentationIsDue = true;
                    return;
                }
                const auto protectedPage = Retained<Page>::Share(link->page);
                link->Present();
            });
        }
        if (isLate && ProgramWebKitVersion() == WebKitVersion::V616) callback(nullptr, context);
    });
}

void PageLoader::endPresentation() {
    runInOrder([link = link] { link->EndPresentation(); });
}

bool PageLoader::ShouldKeepCurrentBackForwardListItem(const BackForwardListItem& item) const {
    if (!loaderClient || !loaderClient->shouldKeepCurrentBackForwardListItemInList) return true;
    return loaderClient->shouldKeepCurrentBackForwardListItemInList(&page, &item, loaderClient->base.clientInfo);
}

void PageLoader::DidChangeBackForwardList(const Retained<BackForwardListItem>& added, std::vector<Retained<Object>> removed) {
    const auto protectedPage = Retained<Page>::Share(&page);
    const MessageHold hold({link});
    if (loaderClient && loaderClient->didChangeBackForwardList) {
        const auto removedItems = removed.empty() ? nullptr : Make<Array>(std::move(removed));
        loaderClient->didChangeBackForwardList(&page, added.Get(), removedItems.Get(), loaderClient->base.clientInfo);
    }
    updateCanGoBackAndForward();
}

void PageLoader::RestoreBackForwardList(SessionHistory history) {
    if (!history.currentIndex) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    static_cast<BackForwardList&>(*page.backForwardList).Restore(std::move(history.items), *history.currentIndex);
    updateCanGoBackAndForward();
}

void PageLoader::RestoreSession(SessionHistory history, const char* function) {
    const auto protectedPage = Retained<Page>::Share(&page);
    const auto provisionalURL = history.provisionalURL;
    const bool hasList = history.currentIndex.has_value();
    RestoreBackForwardList(std::move(history));
    if (!std::holds_alternative<std::monostate>(provisionalURL)) return LoadURL(EncodeUtf8(CharactersOf(provisionalURL)), ExternalAddresses::OnlyOtherSchemes, function);
    if (!hasList) return;
    if (const auto item = static_cast<const BackForwardList&>(*page.backForwardList).ItemFromCurrent(0)) GoToItem(item, function);
}

void PageLoader::updateCanGoBackAndForward() {
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto& list = static_cast<const BackForwardList&>(*page.backForwardList);
    pageLoadState.SetCanGoBack(list.BackCount() != 0);
    pageLoadState.SetCanGoForward(list.ItemFromCurrent(1).Get() != nullptr);
}

void PageLoader::LogBackNavigation(std::size_t delta) {
    const auto number = std::to_string(delta);
    logDiagnosticMessage(u"backNavigationDelta", delta > kMaximumLoggedDelta ? u"over10" : std::u16string(number.begin(), number.end()));
}

void PageLoader::FocusMainFrame() {
    post([](PageLoader& loader) {
        if (!loader.page.focusedFrame) loader.page.focusedFrame = loader.page.mainFrame;
    });
}

void PageLoader::Close() {
    if (page.isClosed) return;
    Locked(questionsMutex, [this] { page.isClosed = true; });
    FirstError error;
    error.Keep([this] { reportPageLoadResult(LoadResult::Cancelled); });
    page.inspector->page = nullptr;
    if (page.backForwardList) static_cast<BackForwardList&>(*page.backForwardList).Detach();
    disconnectFrame();
    error.Keep([this] { endQuestions(); });
    loaderClient.reset();
    navigationClient = {};
    policyClient.reset();
    diagnosticLoggingClient = {};
    page.focusedFrame = nullptr;
    error.Keep([this] { endPresentation(); });
    const std::size_t shutdownPreventingScope = ProgramWebKitVersion() == WebKitVersion::V610 ? 0 : 1;
    process->shutdownPreventingScopes += shutdownPreventingScope;
    DispatchOnMainRunLoop([closing = process, link = link, shutdownPreventingScope] {
        if (link->page) link->page->loader->isWebPageClosed = true;
        closing->shutdownPreventingScopes -= shutdownPreventingScope;
        closing->MaybeShutDown();
    });
    dispatchToWebPage([link = link] {
        DispatchOnMainRunLoop([link] {
            DispatchOnMainRunLoop([link] {
                link->ForgetDocuments();
            });
        });
    });
    leaveProcess();
    if (page.configuration) page.configuration->relatedPage = nullptr;
    error.Throw();
}

void PageLoader::Terminate() {
    const auto ended = process;
    if (!ended->running) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    std::vector<std::shared_ptr<Link>> links;
    for (const auto* attached : ended->pages) links.push_back(attached->loader->link);

    const MessageHold hold(std::move(links));
    ended->running = false;
    FirstError error;
    if (const auto connection = ended->connection; connection && connection->client.didClose)
        error.Keep([&connection] { connection->client.didClose(connection.Get(), connection->client.base.clientInfo); });

    std::vector<Retained<Page>> pages;
    for (auto* attached : ended->pages) pages.push_back(Retained<Page>::Share(attached));

    error.Keep([&ended] { ended->End(); });
    for (const auto& attached : pages) error.Keep([&attached] { attached->loader->disconnectFrame(); });
    if (ProgramWebKitVersion() == WebKitVersion::V610) {
        for (const auto& attached : pages) resetPagesAndDispatchTermination({&attached, 1}, [&attached] { attached->loader->dispatchProcessDidTerminate(); }, error);
        return error.Throw();
    }
    resetPagesAndDispatchTermination(pages, [&pages] {
        for (const auto& attached : pages) attached->loader->dispatchProcessDidTerminate();
    }, error);
    error.Throw();
}

DocumentSettings PageLoader::documentSettings() const {
    const Preferences& preferences = PreferencesOf(page);
    return {preferences.GetString(u"DefaultTextEncodingName").value_or(std::u16string()), preferences.GetBool(u"UsesEncodingDetector"),
        preferences.GetBool(u"JavaScriptEnabled"), preferences.GetBool(u"HTTPEquivEnabled"),
        {preferences.GetBool(u"WebSecurityEnabled"), preferences.GetBool(u"AllowUniversalAccessFromFileURLs"), preferences.GetBool(u"AllowFileAccessFromFileURLs"),
            preferences.GetBool(u"NeedsStorageAccessFromFileURLsQuirk"), static_cast<WebCoreAbi::StorageBlockingPolicy>(preferences.GetUInt32(u"StorageBlockingPolicy"))},
        PoolOf(page).secureSchemes};
}

void PageLoader::startSettings() {
    if (ProgramWebKitVersion() != WebKitVersion::V613) return;
    const Preferences& preferences = PreferencesOf(page);
    supportsAsyncScrolling = WebCoreAbi::SupportsAsyncScrolling(preferences);
    if (!settings) settings = std::make_shared<LaunchSettings>();
    settings->SetStart([preferences = preferences.ExactCopy(), page = WebCoreAbi::PageStart{page.backgroundExtendsBeyondPage, page.useFixedLayout}](WebCoreAbi::Settings& started) {
        WebCoreAbi::StartPage(started, *preferences, page);
    });
    if (_ZN3WTF13isMainRunLoopEv()) settings->Started();
}

void PageLoader::changeSettings(LaunchSettings::Change change) {
    if (!hasRunningProcess() || !settings) return;
    dispatchToWebPage([settings = settings, sender = std::weak_ptr(process), change = std::move(change)] {
        const auto sending = sender.lock();
        if (sending && sending->running) change(settings->Started());
    });
}

void PageLoader::RequireNoWebPage(const char* function) const {
    if (hasRunningProcess()) NotImplemented_nid_no_patch(function);
}

void PageLoader::RequireTextDocument(const DocumentLoad& document, bool hasUserStyle, const char* function) {
    if (document.source.isMarkup || hasUserStyle) NotImplemented_nid_no_patch(function);
}

void PageLoader::AskWebPage(WebProcess::Answer answer, bool endsWithCommit) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) {
        const auto question = Locked(questionsMutex, [&]() -> std::optional<std::uint64_t> {
            if (!hasRunningProcess()) return std::nullopt;
            openQuestions.push_back({++lastQuestion, std::move(answer), endsWithCommit});
            return lastQuestion;
        });
        if (!question) return answer(false);
        return postToWebPage([question = *question](PageLoader& loader) {
            loader.post([question](PageLoader& answering) { answering.answerQuestion(question, true); });
        });
    }
    std::weak_ptr<WebProcess> asked;
    const auto question = Locked(questionsMutex, [&] {
        asked = process;
        return process->Ask(answer);
    });
    if (!question) return DispatchOnMainRunLoop([answer = std::move(answer)] { answer(false); });
    if (isWebPageClosed) return;
    dispatchToWebPage([link = link, asked = std::move(asked), question = *question] {
        Link::Dispatch(link, [asked, question] {
            if (const auto answering = asked.lock()) answering->AnswerQuestion(question);
        });
    });
}

bool PageLoader::HasUserStyle() const {
    return HasStyleSheets(page.configuration->userContentController.Get());
}

void PageLoader::AskForDocument(const PageLoader* shown, DocumentAnswer answer, bool endsWithCommit) {
    const auto read = std::make_shared<AskedDocument>();
    if (shown && isInProcessOf(*shown)) {
        dispatchToWebPage([link = link, shown = shown->link, receiver = currentProcess(), userContent = shown->page.configuration->userContentController, read] {
            Link::RunAfterEarlierMessagesOf(shown, link, receiver, [shown, userContent, read] {
                const auto& document = shown->document;
                *read = {document, shown->page ? shown->page->loader->provisionalLoad : nullptr, shown->emptyDocument, HasStyleSheets(userContent.Get()), document && document->hasLostData};
            });
        });
    }
    AskWebPage([read, answer = std::move(answer)](bool isFromWebPage) { answer(isFromWebPage, isFromWebPage ? *read : AskedDocument()); }, endsWithCommit);
}

void PageLoader::AskWebPageForText(std::function<void()> answerEmpty, const char* function) {
    if (HasReadableWebPage()) NotImplemented_nid_no_patch(function);
    AskWebPage([answerEmpty = std::move(answerEmpty), function](bool isFromWebPage) {
        if (isFromWebPage) NotImplemented_nid_no_patch(function);
        answerEmpty();
    }, true);
}

void PageLoader::RequireNoDocument(const char* function) const {
    if (pageLoadState.CommittedURL()) NotImplemented_nid_no_patch(function);
}

void PageLoader::RequireNoRenderTree(const char* function) const {
    if (lostDocument) NotImplemented_nid_no_patch(function);
    RequireNoDocument(function);
    RequireNoWebPage(function);
}

void PageLoader::RequireNoPages(const char* function) const {
    if (lostPagedDocument) NotImplemented_nid_no_patch(function);
    if (page.paginationMode) RequireNoDocument(function);
}

std::shared_ptr<WebProcess> PageLoader::EnsureRunningProcess(const char* function) {
    if (!hasRunningProcess()) launchProcess(function);
    return process;
}

std::vector<Page*> PageLoader::RelatedPages() const {
    std::vector<Page*> related;
    for (auto* other : process->pages) {
        if (other == &page) continue;
        if (process->launched || other->configuration->websiteDataStore.Get() == page.configuration->websiteDataStore.Get()) related.push_back(other);
    }
    return related;
}

std::int32_t PageLoader::ProcessIdentifier() const {
    return page.isClosed ? 0 : process->identifier;
}

Object& PageLoader::Context() const {
    return process->context ? *process->context : *page.configuration->context;
}

void PageLoader::SetPageScaleFactor(double scale) {
    page.pageScaleFactor = scale;
    if (hasRunningProcess()) postToWebPage([scale](PageLoader& loader) { loader.webPageSetPageScaleFactor(scale); });
}

bool PageLoader::HidesScales() const {
    return ProgramWebKitVersion() == WebKitVersion::V610 && !hasRunningProcess();
}

bool PageLoader::hasRunningProcess() const {
    return !page.isClosed && isAttachedToProcess;
}

std::weak_ptr<WebProcess> PageLoader::currentProcess() const {
    const std::lock_guard lock(questionsMutex);
    return process;
}

std::shared_ptr<WebProcess> PageLoader::replaceProcess(std::shared_ptr<WebProcess> next) {
    const std::lock_guard lock(questionsMutex);
    return std::exchange(process, std::move(next));
}

bool PageLoader::isInProcessOf(const PageLoader& other) const {
    return IsSameProcess(currentProcess(), other.currentProcess());
}

bool PageLoader::HasReadableWebPage() const {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return hasRunningProcess();
    return !isWebPageClosed && Locked(questionsMutex, [this] { return process->IsReadable(); });
}

void PageLoader::dispatchInOrder(std::function<void()> message) {
    Link::Dispatch(link, std::move(message));
}

void PageLoader::runInOrder(std::function<void()> task) {
    if (_ZN3WTF13isMainRunLoopEv() && !link->waitingTasks) return task();
    ++link->waitingTasks;
    dispatchInOrder([link = link, task = std::move(task)] {
        --link->waitingTasks;
        task();
    });
    WtfAbi::WakeUpRunLoop(*_ZN3WTF7RunLoop4mainEv());
}

std::function<void()> PageLoader::deliveryOf(Message message) const {
    return [link = link, sender = currentProcess(), message = std::move(message)] {
        const auto sending = sender.lock();
        if (!link->page || link->page->isClosed || !sending || !sending->running) return;
        const auto protectedPage = Retained<Page>::Share(link->page);
        message(*protectedPage->loader);
    };
}

void PageLoader::post(Message message) {
    dispatchInOrder(deliveryOf(std::move(message)));
}

void PageLoader::dispatchToWebPage(std::function<void()> message) {
    dispatchInOrder([link = link, receiver = currentProcess(), message = std::move(message)] { Link::DeliverToWebProcess(link, receiver, message); });
}

void PageLoader::postToWebPage(Message message) {
    dispatchToWebPage(deliveryOf(std::move(message)));
}

void PageLoader::postToWebPageByWayOfNetworkProcess(Message message) {
    if (ProgramWebKitVersion() != WebKitVersion::V616) return postToWebPage(std::move(message));
    askNetworkProcess([message = std::move(message)](PageLoader& loader) { loader.postToWebPage(message); });
}

void PageLoader::askNetworkProcess(Message message) {
    post(std::move(message));
}

void PageLoader::answerQuestion(std::uint64_t question, bool isFromWebPage) {
    const auto answer = Locked(questionsMutex, [&]() -> WebProcess::Answer {
        const auto asked = std::ranges::find(openQuestions, question, &Question::identifier);
        if (asked == openQuestions.end()) return nullptr;
        auto taken = std::move(asked->answer);
        openQuestions.erase(asked);
        return taken;
    });
    if (answer) answer(isFromWebPage);
}

void PageLoader::endQuestions() {
    const auto ended = Locked(questionsMutex, [this] { return std::exchange(openQuestions, {}); });
    FirstError error;
    for (const auto& question : ended) error.Keep([&question] { question.answer(false); });
    error.Throw();
}

void PageLoader::endQuestionsWithCommit() {
    const auto ending = Locked(questionsMutex, [this] {
        std::vector<std::uint64_t> identifiers;
        for (const auto& question : openQuestions) {
            if (question.endsWithCommit) identifiers.push_back(question.identifier);
        }
        return identifiers;
    });
    FirstError error;
    for (const auto question : ending) error.Keep([this, question] { answerQuestion(question, false); });
    error.Throw();
}

void PageLoader::launchProcess(const char* function) {
    auto& pool = PoolOf(page);
    const auto& bundlePath = pool.configuration->injectedBundlePath;
    if (bundlePath && !bundlePath->empty()) NotImplemented_nid_no_patch((std::string(function) + ": a context with an injected bundle").c_str());

    leaveProcess();
    const auto related = Retained<Page>::Share(static_cast<Page*>(page.configuration->relatedPage.Get()));
    auto launched = related && !related->isClosed ? Of(related.Get(), function).EnsureRunningProcess(function) : nullptr;
    std::erase_if(pool.webProcesses, [](const auto& candidate) { return candidate.expired(); });
    for (const auto& candidate : pool.webProcesses) {
        const auto running = candidate.lock();
        if (!launched && pool.usesSingleWebProcess && running && running->running) launched = running;
    }
    if (!launched) {
        launched = std::make_shared<WebProcess>();
        launched->launched = true;
        launched->running = true;
        launched->context = Retained<Object>::Share(&pool);
        launched->connection = Make<Connection>();
        launched->objectIdentifier = WtfAbi::GenerateObjectIdentifier();
        dispatchInOrder([launching = std::weak_ptr(launched), sharedPool = Retained<ProcessPool>::Share(&pool)] {
            if (const auto process = launching.lock()) DidFinishLaunching(*sharedPool, *process);
        });
        AskForInitializationUserData(pool);
        pool.webProcesses.push_back(launched);
    }
    if (process != launched) leaveProcess();
    auto previous = replaceProcess(std::move(launched));
    FirstError error;
    if (previous.use_count() == 1) error.Keep([&previous] { previous->AnswerOpenQuestions(); });
    previous = nullptr;
    if (page.isClosed) return error.Throw();
    const bool hasJoined = std::ranges::find(process->pages, &page) != process->pages.end();
    if (!hasJoined) process->Join(page);
    Locked(questionsMutex, [this] { isAttachedToProcess = true; });
    if (!hasJoined) InitializeWebPage();
    page.inspector->page = &page;
    error.Keep([this] { pageLoadState.DidSwapWebProcesses(); });
    error.Throw();
}

void PageLoader::leaveProcess() {
    const auto left = process;
    left->Leave(page);
    left->MaybeShutDown();
}

void PageLoader::disconnectFrame() {
    const auto frame = std::exchange(page.mainFrame, nullptr);
    if (frame) frame->page = nullptr;
    if (activeListener) activeListener->Answer(FramePolicyListener::Decision::Ignore);
}

void PageLoader::resetStateAfterProcessExited() {
    if (!hasRunningProcess()) return;
    if (pageLoadState.CommittedURL()) {
        lostDocument = true;
        if (page.paginationMode) lostPagedDocument = true;
    }
    Locked(questionsMutex, [this] { isAttachedToProcess = false; });
    page.activeDOMObjectsAndAnimationsSuspended = false;
    page.mainFrame = nullptr;
    page.focusedFrame = nullptr;
    settings = nullptr;
    FirstError error;
    error.Keep([this] { endPresentation(); });
    page.inspector->page = nullptr;
    EnsureOnMainRunLoop([link = link] {
        link->ForgetDocuments();
        if (!link->page) return;
        auto& loader = *link->page->loader;
        if (loader.currentItem) loader.currentItem->unsentPolicy.reset();
        loader.currentItem = nullptr;
        loader.provisionalItem = nullptr;
        loader.askedLoadType = LoadType::Standard;
        loader.webPageLoadType = LoadType::Standard;
        loader.webPageScaleFactor = 1.0f;
    });
    error.Keep([this] { endQuestions(); });
    pageLoadState.Reset();
    error.Throw();
}

void PageLoader::resetPagesAndDispatchTermination(std::span<const Retained<Page>> pages, const std::function<void()>& dispatch, FirstError& error) {
    if (pages.empty()) return error.Keep(dispatch);
    auto& loader = *pages.back()->loader;
    error.Keep([&] {
        const PageLoadState::Transaction transaction(loader.pageLoadState);
        error.Keep([&loader] { loader.resetStateAfterProcessExited(); });
        resetPagesAndDispatchTermination(pages.first(pages.size() - 1), dispatch, error);
    });
}

void PageLoader::dispatchProcessDidTerminate() {
    if (loaderClient || !navigationClient.webProcessDidTerminate) return;
    navigationClient.webProcessDidTerminate(&page, kTerminationRequestedByClient, navigationClient.base.clientInfo);
}

bool PageLoader::swapsProcess(const PolicyQuestion& question) const {
    const auto& configuration = *PoolOf(page).configuration;
    const bool swapsOnNavigation = configuration.processSwapsOnNavigationFromClient.value_or(configuration.processSwapsOnNavigationFromExperimentalFeatures);
    if (!swapsOnNavigation || !process->hasCommittedLoad) return false;
    if (const auto& item = question.load->targetItem; item && item->lastProcess.lock() == process) return false;

    const auto target = ParseURL(question.address);
    if (target.scheme == "about" || target.scheme == "data") return false;
    if (question.isBlobOfShownDocument) return false;

    auto sourceAddress = pageLoadState.CommittedURL();
    const auto* related = static_cast<const Page*>(page.configuration->relatedPage.Get());
    if (!sourceAddress && related && related->loader) sourceAddress = related->loader->pageLoadState.CommittedURL();
    if (!sourceAddress) return false;
    const auto source = ParseURL(*sourceAddress);

    const auto version = ProgramWebKitVersion();
    if (version != WebKitVersion::V610 && !IsOfNetwork(source) && source.scheme == target.scheme) return false;
    if (!source.isValid || !target.isValid || IsOfSite(source, SiteOf(target))) return false;
    if (source.scheme != "about") return true;
    return version == WebKitVersion::V616 && process->hasCommittedLoadBesidesAbout && !IsOfSite(target, process->site.value_or(std::string()));
}

void PageLoader::requireNoProcessSwap(const PolicyQuestion& question) const {
    if (!PoolOf(page).usesSingleWebProcess && swapsProcess(question)) NotImplemented_nid_no_patch("WKFramePolicyListenerUse: a process swap on navigation");
}

void PageLoader::assumeReadAccess(const std::string& address) {
    const auto url = ParseURL(address);
    if (!IsLocalFile(url.url)) return;
    const auto directory = PathOfLocalFile(ParseURL(url.text.substr(0, url.url.pathAfterLastSlash)).url);
    if (!directory) return;
    EnsureOnMainRunLoop([link = link, reader = process, directory = *directory] {
        reader->readableDirectories.insert(directory);
        if (link->page) link->page->loader->visitedDirectories.insert(directory);
    });
}

void PageLoader::assumeReadAccessForFile(const std::string& address, const std::optional<std::string>& resourceDirectory) {
    if (resourceDirectory) return assumeReadAccess(*resourceDirectory);
    const auto path = PathOfLocalFile(ParseURL(address).url);
    EnsureOnMainRunLoop([link = link, reader = process, path] {
        if (path && std::ranges::any_of(reader->readableDirectories, [&path](const std::string& directory) { return path->starts_with(directory); })) return;
        reader->mayReadAnyFile = true;
        if (link->page) link->page->loader->mayReadAnyFile = true;
    });
}

std::string PageLoader::currentURL() const {
    if (const auto& active = pageLoadState.ActiveURL(); active && !active->empty()) return *active;
    const auto item = static_cast<const BackForwardList&>(*page.backForwardList).ItemFromCurrent(0);
    return item ? item->Address().value_or(std::string()) : std::string();
}

std::optional<std::string> PageLoader::currentResourceDirectory() const {
    if (const auto& directory = pageLoadState.ResourceDirectory()) return directory;
    const auto item = static_cast<const BackForwardList&>(*page.backForwardList).ItemFromCurrent(0);
    return item ? item->resourceDirectory : std::nullopt;
}

bool PageLoader::mayLoad(const std::string& address) const {
    const auto url = ParseURL(address);
    if (!IsLocalFile(url.url) || mayReadAnyFile || process->mayReadAnyFile) return true;
    const auto path = PathOfLocalFile(url.url);
    if (!path) return false;
    const auto holdsFile = [&path](const std::string& directory) { return path->starts_with(directory); };
    if (std::ranges::any_of(visitedDirectories, holdsFile) || std::ranges::any_of(process->readableDirectories, holdsFile)) return true;
    return BackForwardListItem::AnyOf([&path](const std::string& other) { return PathOfLocalFile(ParseURL(other).url) == path; });
}

void PageLoader::setUpPolicyListener(FramePolicyListener& listener, std::function<void(PageLoader&, const FramePolicyListener&)> receive) {
    if (activeListener) activeListener->Answer(FramePolicyListener::Decision::Ignore);
    activeListener = Retained<FramePolicyListener>::Share(&listener);
    listener.completionHandler = [link = link, receive = std::move(receive)](FramePolicyListener& answered) {
        const MessageHold hold({link});
        const auto protectedPage = Retained<Page>::Share(link->page);
        const auto protectedListener = Retained<FramePolicyListener>::Share(&answered);
        auto& loader = *protectedPage->loader;
        receive(loader, answered);
        if (loader.activeListener.Get() == &answered) loader.activeListener = nullptr;
    };
}

void PageLoader::receivedPolicyDecision(const PolicyQuestion& question, const FramePolicyListener& listener) {
    if (!hasRunningProcess()) return;
    using Decision = FramePolicyListener::Decision;
    if (listener.decision == Decision::Download) NotImplemented_nid_no_patch("WKFramePolicyListenerDownload: a page load");
    const bool use = listener.decision == Decision::Use || listener.decision == Decision::UseInNewProcess;
    if (use && !PoolOf(page).usesSingleWebProcess) {
        if (listener.decision == Decision::UseInNewProcess) NotImplemented_nid_no_patch("WKFramePolicyListenerUseInNewProcess: a page load");
        const auto* policies = static_cast<const WebsitePolicies*>(listener.policies.Get());
        if (policies && policies->websiteDataStore && policies->websiteDataStore.Get() != page.configuration->websiteDataStore.Get())
            NotImplemented_nid_no_patch("WKFramePolicyListenerUseWithPolicies: another website data store");
    }
    const bool isOnMainRunLoop = _ZN3WTF13isMainRunLoopEv();
    if (use && isOnMainRunLoop) requireNoProcessSwap(question);
    if (use && question.item) {
        const auto address = question.item->Address().value_or(std::string());
        if (IsLocalFile(ParseURL(address).url)) assumeReadAccessForFile(address, question.item->resourceDirectory);
    }

    const PageLoadState::Transaction transaction(pageLoadState);
    if (!use && question.navigationID == pageLoadState.PendingAPIRequestID()) pageLoadState.ClearPendingAPIRequest();
    const auto userAgentFor = use && question.needsUserAgent ? userAgentOfPage() : nullptr;
    const auto answer = [question, use, isOnMainRunLoop, userAgentFor](PageLoader& loader) {
        if (use && !isOnMainRunLoop) loader.requireNoProcessSwap(question);
        if (userAgentFor) question.load->userAgent = userAgentFor(question.address);
        loader.webPageReceivedPolicyDecision(question.load, use);
    };
    if (use) postToWebPageByWayOfNetworkProcess(answer);
    else postToWebPage(answer);
}

void PageLoader::receivedResponsePolicyDecision(const PolicyQuestion& question, const FramePolicyListener& listener) {
    using Decision = FramePolicyListener::Decision;
    if (listener.decision == Decision::UseInNewProcess) GuestFault_nid_no_patch("WKFramePolicyListenerUseInNewProcess: the response of a page load");
    if (!hasRunningProcess()) return;
    if (listener.decision == Decision::Download) NotImplemented_nid_no_patch("WKFramePolicyListenerDownload: the response of a page load");

    const bool use = listener.decision == Decision::Use;
    const PageLoadState::Transaction transaction(pageLoadState);
    if (!use && question.navigationID == pageLoadState.PendingAPIRequestID()) pageLoadState.ClearPendingAPIRequest();
    postToWebPage([load = question.load, use](PageLoader& loader) { loader.webPageReceivedResponsePolicyDecision(load, use); });
}

static std::string MethodOf(const RequestForm& form) { return form.IsPost() ? "POST" : "GET"; }

static Retained<URLRequest> RequestFor(const std::string& address, const std::string& firstParty, const RequestForm& form) {
    auto request = Make<URLRequest>(Make<URL>(address));
    request->httpMethod = MethodOf(form);
    request->firstPartyForCookies = Make<URL>(firstParty);
    return request;
}

void PageLoader::askPolicyClient(const Load& load, const Retained<FramePolicyListener>& listener) const {
    const auto client = *policyClient;
    const auto frame = page.mainFrame;
    const auto request = RequestFor(load->CurrentURL(), load->fields.firstPartyURL, load->fields.form);
    const auto originalRequest = load->isFirstPageOfProcess ? RequestFor(load->CurrentURL(), load->fields.firstPartyURL, load->fields.form) : RequestFor(load->originalURL, load->originalFirstPartyURL, load->firstForm);
    const auto type = load->sendsFormAgain || (IsReload(load->type) && load->firstForm.IsPost()) ? kNavigationTypeFormResubmitted
                    : IsReload(load->type)                            ? kNavigationTypeReload
                    : load->targetItem && !load->isFirstPageOfProcess ? kNavigationTypeBackForward
                                                                      : kNavigationTypeOther;
    if (client.decidePolicyForNavigationAction_deprecatedForUseWithV0)
        client.decidePolicyForNavigationAction_deprecatedForUseWithV0(&page, frame.Get(), type, 0, kNoMouseButton, request.Get(), listener.Get(), nullptr, client.base.clientInfo);
    else if (client.decidePolicyForNavigationAction_deprecatedForUseWithV1)
        client.decidePolicyForNavigationAction_deprecatedForUseWithV1(&page, frame.Get(), type, 0, kNoMouseButton, frame.Get(), request.Get(), listener.Get(), nullptr, client.base.clientInfo);
    else if (client.decidePolicyForNavigationAction)
        client.decidePolicyForNavigationAction(&page, frame.Get(), type, 0, kNoMouseButton, frame.Get(), originalRequest.Get(), request.Get(), listener.Get(), nullptr, client.base.clientInfo);
    else
        listener->Answer(FramePolicyListener::Decision::Use);
}

void PageLoader::callNavigationClient(WKPageNavigationCallback WKPageNavigationClientV0::*callback, const Load& load) {
    const auto function = navigationClient.*callback;
    if (function) function(&page, load->navigation.Get(), nullptr, navigationClient.base.clientInfo);
}

void PageLoader::callLoaderClient(WKPageFrameLoadCallback WKPageLoaderClientV0::*callback, const Retained<Frame>& frame) {
    const auto function = (*loaderClient).*callback;
    if (function) function(&page, frame.Get(), nullptr, loaderClient->base.clientInfo);
}

void PageLoader::didCreateMainFrame(bool isFocused, const std::u16string& defaultEncoding) {
    link->emptyDocument = DecodeDocument({}, {}, defaultEncoding, true);
    page.mainFrame = Make<Frame>();
    page.mainFrame->frameID = NextFrameIdentifier();
    page.mainFrame->loadState = kFrameFinished;
    page.mainFrame->page = &page;
    if (isFocused) page.focusedFrame = page.mainFrame;
}

void PageLoader::decidePolicyForNavigationAction(const Load& load) {
    const PageLoadState::Transaction transaction(pageLoadState);
    if (load->navigation && load->CurrentURL() != pageLoadState.PendingAPIRequestURL()) pageLoadState.ClearPendingAPIRequest();
    if (!mayLoad(load->CurrentURL())) return postToWebPage([load](PageLoader& loader) { loader.webPageReceivedPolicyDecision(load, false); });
    if (!load->navigation) load->navigation = Make<Navigation>(++lastNavigationID);

    const auto action = Make<NavigationAction>();
    const auto listener = Make<FramePolicyListener>();
    const PolicyQuestion question{load, load->CurrentURL(), load->navigation->navigationID, load->reloadedItem ? load->reloadedItem : load->targetItem, load->isBlobOfShownDocument, load->readsAddress && load->redirects == 0};
    setUpPolicyListener(*listener, [question](PageLoader& loader, const FramePolicyListener& answered) { loader.receivedPolicyDecision(question, answered); });
    if (policyClient)
        askPolicyClient(load, listener);
    else if (navigationClient.decidePolicyForNavigationAction)
        navigationClient.decidePolicyForNavigationAction(&page, action.Get(), listener.Get(), nullptr, navigationClient.base.clientInfo);
    else
        listener->Answer(FramePolicyListener::Decision::Use);
}

void PageLoader::decidePolicyForResponse(const Load& load) {
    const bool canShowMIMEType = CanShow(load->mimeType);
    const auto listener = Make<FramePolicyListener>();
    const PolicyQuestion question{load, load->CurrentURL(), load->navigation->navigationID, nullptr, false, false};
    setUpPolicyListener(*listener, [question](PageLoader& loader, const FramePolicyListener& answered) { loader.receivedResponsePolicyDecision(question, answered); });
    if (!policyClient) {
        if (!navigationClient.decidePolicyForNavigationResponse) return listener->Answer(FramePolicyListener::Decision::Use);
        const auto response = Make<NavigationResponse>(canShowMIMEType);
        return navigationClient.decidePolicyForNavigationResponse(&page, response.Get(), listener.Get(), nullptr, navigationClient.base.clientInfo);
    }

    const auto client = *policyClient;
    const auto frame = page.mainFrame;
    const auto filename = load->response.SuggestedFilename();
    const auto response = Make<URLResponse>(Make<URL>(WithoutSignIn(load->requestURL)), String::FromUtf8(load->mimeType.c_str()), load->response.statusCode,
        filename ? Make<String>(*filename) : nullptr, load->response.IsAttachment(), load->response.expectedLength);
    const auto request = RequestFor(load->requestURL, load->CurrentURL(), load->fields.form);
    if (client.decidePolicyForResponse_deprecatedForUseWithV0)
        client.decidePolicyForResponse_deprecatedForUseWithV0(&page, frame.Get(), response.Get(), request.Get(), listener.Get(), nullptr, client.base.clientInfo);
    else if (client.decidePolicyForResponse)
        client.decidePolicyForResponse(&page, frame.Get(), response.Get(), request.Get(), canShowMIMEType, listener.Get(), nullptr, client.base.clientInfo);
    else
        listener->Answer(FramePolicyListener::Decision::Use);
}

void PageLoader::didStartProgress() {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidStartProgress();
    pageLoadState.CommitChanges();
}

void PageLoader::didChangeProgress(double value) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidChangeProgress(value);
    pageLoadState.CommitChanges();
}

void PageLoader::didFinishProgress() {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidFinishProgress();
    pageLoadState.CommitChanges();
}

void PageLoader::setNetworkRequestsInProgress(bool networkRequestsInProgress) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetNetworkRequestsInProgress(networkRequestsInProgress);
}

void PageLoader::didStartProvisionalLoad(const Load& load) {
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto frame = page.mainFrame;
    pageLoadState.ClearPendingAPIRequest();
    NoteSite(*process, ParseURL(load->url));
    reportPageLoadResult(LoadResult::Cancelled);
    pageLoadStart = std::chrono::steady_clock::now();
    pageLoadState.DidStartProvisionalLoad(load->url, load->unreachableURL);
    SetUnreachableURL(*frame, UnreachableURLOf(*load));
    frame->loadState = kFrameProvisional;
    frame->provisionalURL = Make<URL>(load->url);

    pageLoadState.CommitChanges();
    if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didStartProvisionalLoadForFrame, frame);
    else callNavigationClient(&WKPageNavigationClientV0::didStartProvisionalNavigation, load);
}

void PageLoader::didChangeProvisionalURL(const std::string& address) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidReceiveServerRedirectForProvisionalLoad(address);
    page.mainFrame->provisionalURL = Make<URL>(address);
}

void PageLoader::didReceiveServerRedirect(const Load& load, const std::string& address) {
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto frame = page.mainFrame;
    didChangeProvisionalURL(address);
    pageLoadState.CommitChanges();
    if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didReceiveServerRedirectForProvisionalLoadForFrame, frame);
    else callNavigationClient(&WKPageNavigationClientV0::didReceiveServerRedirectForProvisionalNavigation, load);
}

void PageLoader::didFailProvisionalLoad(const Load& load, const LoadError& reason) {
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto frame = page.mainFrame;
    if (ProgramWebKitVersion() == WebKitVersion::V616 && !mayLoad(reason.address.value_or(load->requestURL)))
        NotImplemented_nid_no_patch("NKWebKit page load: an error that ends the web process");
    reportPageLoadResult(reason.isCancellation ? LoadResult::Cancelled : LoadResult::Failed);
    pageLoadState.DidFailProvisionalLoad();
    frame->loadState = kFrameFinished;
    frame->provisionalURL = nullptr;
    frame->unreachableURL = frame->lastUnreachableURL;

    pageLoadState.CommitChanges();
    isHandlingFailedLoad = true;
    failingURL = load->requestURL;
    const auto failure = Make<Error>(reason.domain, reason.code, reason.description, reason.address.value_or(load->requestURL));
    FirstError error;
    error.Keep([&] {
        if (loaderClient) {
            if (loaderClient->didFailProvisionalLoadWithErrorForFrame)
                loaderClient->didFailProvisionalLoadWithErrorForFrame(&page, frame.Get(), failure.Get(), nullptr, loaderClient->base.clientInfo);
        } else if (navigationClient.didFailProvisionalNavigation) {
            navigationClient.didFailProvisionalNavigation(&page, load->navigation.Get(), failure.Get(), nullptr, navigationClient.base.clientInfo);
        }
    });
    isHandlingFailedLoad = false;
    failingURL.clear();
    error.Throw();
}

void PageLoader::didCommitLoad(const Load& load) {
    process->hasCommittedLoad = true;
    if (!load->CurrentURL().starts_with("about:")) process->hasCommittedLoadBesidesAbout = true;
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto certificateInfo = ProgramWebKitVersion() == WebKitVersion::V616 ? nullptr : Make<CertificateInfo>();
    if (certificateInfo && load->readsAddress) static_cast<CertificateInfo&>(*certificateInfo).hasServerCertificates = load->requestURL.starts_with("https:");
    pageLoadState.DidCommitLoad(certificateInfo);
    const auto frame = page.mainFrame;
    FirstError error;
    error.Keep([this] { endQuestionsWithCommit(); });
    frame->loadState = kFrameCommitted;
    frame->certificateInfo = certificateInfo;
    frame->url = std::exchange(frame->provisionalURL, nullptr);
    frame->title = nullptr;
    frame->mimeType = String::FromUtf8(load->mimeType.c_str());
    frame->isDisplayingMarkupDocument = load->mimeType == "text/html";
    const bool keepsPageScale = ProgramWebKitVersion() == WebKitVersion::V610 && load->type != LoadType::Standard;
    if (frame->page && !keepsPageScale) page.pageScaleFactor = 1.0;

    error.Throw();
    pageLoadState.CommitChanges();
    if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didCommitLoadForFrame, frame);
    else callNavigationClient(&WKPageNavigationClientV0::didCommitNavigation, load);
}

void PageLoader::didFinishDocumentLoad(const Load& load) {
    callNavigationClient(&WKPageNavigationClientV0::didFinishDocumentLoad, load);
}

void PageLoader::didPopStateWithinPage(const Load& shown) {
    {
        const PageLoadState::Transaction transaction(pageLoadState);
        pageLoadState.ClearPendingAPIRequest();
        pageLoadState.CommitChanges();
    }
    if (const auto function = navigationClient.didSameDocumentNavigation)
        function(&page, shown->navigation.Get(), kSameDocumentNavigationStatePop, nullptr, navigationClient.base.clientInfo);
}

void PageLoader::didReachLayoutMilestone() {
    if (loaderClient && loaderClient->didFirstVisuallyNonEmptyLayoutForFrame)
        NotImplemented_nid_no_patch("WKPageLoaderClient didFirstVisuallyNonEmptyLayoutForFrame");
    if (loaderClient && loaderClient->didLayout) NotImplemented_nid_no_patch("WKPageLoaderClient didLayout");
    if (navigationClient.renderingProgressDidChange) NotImplemented_nid_no_patch("WKPageNavigationClient renderingProgressDidChange");
}

void PageLoader::didFinishLoad(const Load& load) {
    const auto frame = page.mainFrame;
    const auto tellClient = [&] {
        FirstError error;
        error.Keep([&] {
            if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didFinishLoadForFrame, frame);
            else callNavigationClient(&WKPageNavigationClientV0::didFinishNavigation, load);
        });
        error.Keep([this] { reportPageLoadResult(LoadResult::Succeeded); });
        isLoadingAlternateHTMLForFailedLoad = false;
        error.Throw();
    };
    const bool tellsClientInTransaction = ProgramWebKitVersion() == WebKitVersion::V610;
    {
        const PageLoadState::Transaction transaction(pageLoadState);
        pageLoadState.DidFinishLoad();
        frame->loadState = kFrameFinished;
        pageLoadState.CommitChanges();
        if (tellsClientInTransaction) tellClient();
    }
    if (!tellsClientInTransaction) tellClient();
}

void PageLoader::didDisplayInsecureContent() {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidDisplayInsecureContent();
    pageLoadState.CommitChanges();
}

void PageLoader::didFailLoad(const Load& load, const LoadError& reason) {
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto frame = page.mainFrame;
    pageLoadState.DidFailLoad();
    frame->loadState = kFrameFinished;

    pageLoadState.CommitChanges();
    const auto failure = Make<Error>(reason.domain, reason.code, reason.description, load->requestURL);
    FirstError error;
    error.Keep([&] {
        if (loaderClient) {
            if (loaderClient->didFailLoadWithErrorForFrame)
                loaderClient->didFailLoadWithErrorForFrame(&page, frame.Get(), failure.Get(), nullptr, loaderClient->base.clientInfo);
        } else if (navigationClient.didFailNavigation) {
            navigationClient.didFailNavigation(&page, load->navigation.Get(), failure.Get(), nullptr, navigationClient.base.clientInfo);
        }
    });
    error.Keep([&] { reportPageLoadResult(reason.isCancellation ? LoadResult::Cancelled : LoadResult::Failed); });
    error.Throw();
}

void PageLoader::logDiagnosticMessage(std::u16string_view message, std::u16string_view description) {
    const auto client = diagnosticLoggingClient;
    if (!client.logDiagnosticMessage) return;
    const auto messageRef = Make<String>(std::u16string(message));
    const auto descriptionRef = Make<String>(std::u16string(description));
    client.logDiagnosticMessage(&page, messageRef.Get(), descriptionRef.Get(), client.base.clientInfo);
}

void PageLoader::reportPageLoadResult(LoadResult result) {
    if (!pageLoadStart) return;
    const auto pageLoadTime = std::chrono::steady_clock::now() - *std::exchange(pageLoadStart, std::nullopt);
    const auto* outcome = result == LoadResult::Succeeded ? u"succeeded" : result == LoadResult::Failed ? u"failed" : u"canceled";
    const auto* duration = pageLoadTime < std::chrono::seconds(2) ? u"LessThan2Seconds"
        : pageLoadTime < std::chrono::seconds(5) ? u"LessThan5Seconds"
        : pageLoadTime < std::chrono::seconds(20) ? u"LessThan20Seconds"
        : u"MoreThan20Seconds";
    logDiagnosticMessage(u"telemetryPageLoad", std::u16string(outcome) + duration);
    logDiagnosticMessage(u"telemetryPageLoad", u"occurred");
}

void PageLoader::requireNoWebPageDiagnostics() const {
    const auto& client = diagnosticLoggingClient;
    const bool listens = client.logDiagnosticMessage || client.logDiagnosticMessageWithResult || client.logDiagnosticMessageWithEnhancedPrivacy;
    if (listens && static_cast<const Preferences&>(*page.preferences).GetBool(u"DiagnosticLoggingEnabled"))
        NotImplemented_nid_no_patch("WKPageDiagnosticLoggingClient: messages of the web process");
}

void PageLoader::didNavigateWithNavigationData(const std::string& destination, const std::string& original, const RequestForm& originalForm) {
    auto& pool = PoolOf(page);
    const auto client = pool.historyClient;
    if (!client.didNavigateWithNavigationData) return;
    const auto data = Make<NavigationData>(nullptr, destination, original, MethodOf(originalForm));
    const auto frame = page.mainFrame;
    client.didNavigateWithNavigationData(&pool, &page, data.Get(), frame.Get(), client.base.clientInfo);
}

void PageLoader::didPerformServerRedirect(const Load& load) {
    auto& pool = PoolOf(page);
    const auto client = pool.historyClient;
    if (!client.didPerformServerRedirect) return;
    const auto source = Make<URL>(load->url);
    const auto destination = Make<URL>(load->requestURL);
    const auto frame = page.mainFrame;
    client.didPerformServerRedirect(&pool, &page, source.Get(), destination.Get(), frame.Get(), client.base.clientInfo);
}

void PageLoader::didUpdateHistoryTitle(const Load& load) {
    auto& pool = PoolOf(page);
    const auto client = pool.historyClient;
    if (!client.didUpdateHistoryTitle) return;
    const auto title = Make<String>(*load->content.title);
    const auto url = load->readsAddress ? Make<URL>(load->url) : load->IsAlternate() ? UnreachableURLOf(*load) : nullptr;
    const auto frame = page.mainFrame;
    client.didUpdateHistoryTitle(&pool, &page, title.Get(), url.Get(), frame.Get(), client.base.clientInfo);
}

void PageLoader::didReceiveTitle(const std::u16string& title) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetTitle(title);
    page.mainFrame->title = Make<String>(title);
    pageLoadState.CommitChanges();
}

void PageLoader::webPageLoad(const Load& load) {
    requireNoWebPageDiagnostics();
    if (load->usesNetwork && webPageLoadType == LoadType::Reload) load->fields.cacheHeaders = {"Cache-Control: max-age=0"};
    if (load->usesNetwork && webPageLoadType == LoadType::ReloadFromOrigin) load->fields.cacheHeaders = {"Cache-Control: no-cache", "Pragma: no-cache"};
    const auto isOfCurrentItem = [this](const std::optional<std::string>& url) { return currentItem && (url == currentItem->Address() || url == currentItem->OriginalAddress()); };
    if (isOfCurrentItem(load->url)) load->type = LoadType::Same;
    else if (load->IsAlternate() && isOfCurrentItem(load->unreachableURL) && IsReload(webPageLoadType)) load->type = webPageLoadType;
    if (load->IsAlternate() && askedLoadType == LoadType::BackForward && load->unreachableURL == (policyLoad ? policyLoad->url : load->failedURL)) {
        if (currentItem) {
            webPageSavePolicyOfItem();
            webPageSaveScaleOfItem();
        }
        load->type = LoadType::Reload;
    }
    webPageAskPolicy(load);
}

void PageLoader::webPageAskPolicy(const Load& load) {
    if (load->readsAddress) ReadAddress(*load);
    webPageRequireNoFragmentOfShownPage(*load);
    if (load->fields.firstPartyURL.empty()) load->fields.firstPartyURL = load->CurrentURL();
    load->isFirstPageOfProcess = !link->document;
    load->isBlobOfShownDocument = link->document && IsBlobOf(ParseURL(load->url), ParseURL(link->document->url));
    load->originalURL = load->targetItem && !load->fields.form.IsPost() ? load->targetItem->OriginalAddress().value_or(std::string()) : load->url;
    load->originalFirstPartyURL = load->fields.firstPartyURL;
    load->firstForm = load->fields.form;
    if (ProgramWebKitVersion() == WebKitVersion::V616) load->site = SiteOfRequest(load->firstForm.referrer.has_value(), link->document ? link->document->requestURL : std::string(), ParseURL(load->url));
    askedLoadType = load->type;
    if (policyLoad && !provisionalLoad && !arrivingLoad) webPageLoadType = LoadType::Standard;
    Drop(policyLoad);
    policyLoad = load;
    webPageCancelProvisionalLoad();
    if (load->IsAlternate()) {
        webPageTellWaitingTitle();
        return webPageReceivedPolicyDecision(load, true);
    }
    if (!load->url.empty()) post([load](PageLoader& loader) { loader.decidePolicyForNavigationAction(load); });
    if (load->url.empty() || (load->readsAddress && !link->document && load->url.starts_with("about:"))) webPageReceivedPolicyDecision(load, true);
}

void PageLoader::webPageRequireNoFragmentOfShownPage(const DocumentLoad& load) const {
    const auto& shown = link->document;
    if (!shown || load.type == LoadType::Same || IsReload(load.type)) return;
    if (load.url.find('#') != std::string::npos && WithoutFragment(load.url) == WithoutFragment(shown->requestURL))
        NotImplemented_nid_no_patch("NKWebKit page load: a fragment of the address the page shows");
}

void PageLoader::webPageReload(const Retained<Navigation>& navigation, const Retained<BackForwardListItem>& item, LoadType type) {
    const auto shown = link->document;
    if (!shown) return;
    requireNoWebPageDiagnostics();
    const auto address = ParseURL(shown->IsAlternate() ? *shown->unreachableURL : shown->requestURL);
    const auto load = LoadOf(address);
    RequireReadableScheme(*load, address, kPageLoad);
    load->type = type;
    load->navigation = navigation;
    load->reloadedItem = item;
    load->externalAddresses = shown->externalAddresses;
    load->pageSettings = shown->pageSettings;
    load->fields = shown->fields;
    load->fields.form.isOriginLast = false;
    if (!load->fields.reloadHeaders.empty()) load->fields.keptHeaders = std::exchange(load->fields.reloadHeaders, {});
    webPageAskPolicy(load);
}

void PageLoader::webPageSendFormAgain(const Load& load) {
    webPageEndProvisionalLoad(CancelledError(), true);
    const auto again = LoadOfItem(load->targetItem, nullptr);
    again->pageSettings = load->pageSettings;
    again->looksForCachedAnswer = false;
    again->sendsFormAgain = true;
    webPageLoadItem(again);
}

void PageLoader::webPageGoToItem(const Load& load) {
    requireNoWebPageDiagnostics();
    webPageTellWaitingTitle();
    const auto moveListAndLoad = [load](PageLoader& loader) {
        loader.webPageMoveList(load->targetItem, [load](PageLoader& moved) { moved.webPageLoadItem(load); });
    };
    if (currentItem && !webPageShowsCopyOf(*load->targetItem)) webPageStopLoading(moveListAndLoad);
    else moveListAndLoad(*this);
}

void PageLoader::webPageMoveList(const Retained<BackForwardListItem>& item, Message next) {
    ++process->synchronousMessages;
    auto move = deliveryOf([item, next = std::move(next)](PageLoader& loader) {
        const auto waiting = loader.process;
        static_cast<BackForwardList&>(*loader.page.backForwardList).GoToItem(item);
        if (loader.hasRunningProcess() && loader.process == waiting) next(loader);
    });
    dispatchInOrder([waiting = process, move = std::move(move)] {
        FirstError error;
        error.Keep(move);
        error.Keep([&waiting] { waiting->DidAnswerSynchronousMessage(); });
        error.Throw();
    });
}

bool PageLoader::webPageShowsCopyOf(const BackForwardListItem& item) const {
    return currentItem && link->document && currentItem.Get() != &item && ShowsSameDocument(item.state.mainFrame, currentItem->state.mainFrame);
}

void PageLoader::webPageShowCopy(const Load& load) {
    const auto address = load->targetItem->Address().value_or(std::string());
    const auto& shown = link->document;
    if (address != (shown->IsAlternate() ? *shown->unreachableURL : shown->CurrentURL()))
        NotImplemented_nid_no_patch("NKWebKit page load: a copy of the item that is shown with another address");
    webPageSaveScaleOfItem();
    currentItem = load->targetItem;
    if (ProgramWebKitVersion() == WebKitVersion::V616) webPageLoadType = LoadType::BackForward;
    post([address, shown](PageLoader& loader) { loader.didNavigateWithNavigationData(address, address, shown->firstForm); });
    post([load](PageLoader&) { load->fields.form.SaveIn(load->targetItem->state.mainFrame); });
    post([shown](PageLoader& loader) { loader.didPopStateWithinPage(shown); });
    if (currentItem->pageScaleFactor) webPageSetPageScaleFactor(*currentItem->pageScaleFactor);
}

void PageLoader::webPageLoadItem(const Load& load) {
    if (webPageShowsCopyOf(*load->targetItem)) return webPageShowCopy(load);
    if (load->targetItem->processWithCachedPage.lock() == process)
        NotImplemented_nid_no_patch("NKWebKit page load: an item whose page the back-forward cache may hold");
    provisionalItem = load->targetItem;
    webPageAskPolicy(load);
}

void PageLoader::webPageIgnorePolicyLoad(Message next) {
    const auto ignored = policyLoad;
    Drop(policyLoad);
    if (ignored && !provisionalLoad && !arrivingLoad) webPageLoadType = LoadType::Standard;
    if (ignored && ignored->type == LoadType::BackForward && currentItem) webPageMoveList(currentItem, std::move(next));
    else next(*this);
}

void PageLoader::webPageStopLoading(Message next) {
    webPageIgnorePolicyLoad([next = std::move(next)](PageLoader& loader) {
        loader.provisionalItem = nullptr;
        const bool movesListBack = loader.provisionalLoad && loader.webPageLoadType == LoadType::BackForward && loader.currentItem;
        loader.webPageCancelProvisionalLoad();
        const auto endStop = [next](PageLoader& stopping) {
            stopping.webPageCancelArrivingLoad();
            next(stopping);
        };
        if (movesListBack) loader.webPageMoveList(loader.currentItem, endStop);
        else endStop(loader);
    });
}

void PageLoader::webPageCancelProvisionalLoad() {
    webPageEndProvisionalLoad(provisionalLoad && provisionalLoad->hasOpenQuestion ? InterruptedForPolicyChangeError() : CancelledError());
}

void PageLoader::webPageEndProvisionalLoad(const LoadError& reason, bool isNetworkFailure) {
    const auto load = provisionalLoad;
    if (!load) return;
    Drop(provisionalLoad);
    load->transfer = nullptr;
    if (load->usesNetwork && !isNetworkFailure) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    post([load, reason](PageLoader& loader) { loader.didFailProvisionalLoad(load, reason); });
    if (reason.ShowsPage()) webPageLoadErrorPage(*load, reason);
    else post(&PageLoader::didFinishProgress);
}

void PageLoader::webPageLoadErrorPage(const DocumentLoad& failed, const LoadError& reason) {
    const auto address = reason.address.value_or(failed.requestURL);
    const auto request = ParseURL(address.empty() ? "about:blank" : address);
    const auto load = MakeLoad();
    load->url = request.text;
    load->requestURL = request.text;
    load->unreachableURL = request.text;
    load->source = ErrorPageOf(reason, request);
    load->settings = documentSettings();
    load->pageSettings = failed.pageSettings;
    ReadContent(*load, kPageLoad);
    load->usesNetwork = IsOfNetwork(request);
    load->isErrorPage = true;
    load->failedURL = failed.requestURL;
    webPageLoad(load);
}

void PageLoader::webPageReceivedPolicyDecision(const Load& load, bool use) {
    if (provisionalLoad == load && std::exchange(load->isRedirecting, false)) return webPageReceivedRedirectPolicyDecision(load, use);
    if (policyLoad != load) return;
    if (!use) return webPageIgnorePolicyLoad([](PageLoader&) {});
    if (load->type == LoadType::BackForward) {
        RequireDefaultTextEncoding(page, kPageLoad);
        RequireReadableScheme(*load, ParseURL(load->url), kPageLoad);
    }
    webPageCancelArrivingLoad();
    policyLoad = nullptr;
    provisionalLoad = load;
    webPageLoadType = load->type;
    load->fields.firstPartyURL = load->CurrentURL();
    if (!load->isErrorPage) post(&PageLoader::didStartProgress);
    post([load](PageLoader& loader) { loader.didStartProvisionalLoad(load); });
    if (load->usesNetwork || load->isErrorPage) post([usesNetwork = load->usesNetwork](PageLoader& loader) { loader.setNetworkRequestsInProgress(usesNetwork); });
    if (!load->readsAddress) return postToWebPage([load](PageLoader& loader) { loader.webPageShowDocument(load); });
    if (load->requestURL.empty()) {
        load->requestURL = "about:blank";
        post([load](PageLoader& loader) { loader.didChangeProvisionalURL(load->requestURL); });
    }
    if (!ParseURL(load->requestURL).isValid) return webPageEndProvisionalLoad(CannotShowURLError());
    if (load->usesNetwork) {
        if (!_ZN3WTF11portAllowedERKNS_3URLE(&load->source.url)) NotImplemented_nid_no_patch("NKWebKit page load: an address with a blocked port");
        return askNetworkProcess([load](PageLoader& network) { network.networkStartTransfer(load); });
    }
    if (!load->readsFile) {
        webPageReadSource(*load);
        return webPageShowDocument(load);
    }
    if (auto address = WithoutHost(ParseURL(load->url)); address != load->requestURL) {
        if (ProgramWebKitVersion() == WebKitVersion::V616) NotImplemented_nid_no_patch("NKWebKit page load: a file address with a host");
        load->requestURL = std::move(address);
        post([load](PageLoader& loader) { loader.didChangeProvisionalURL(load->requestURL); });
    }
    askNetworkProcess([load](PageLoader& network) {
        network.postToWebPage([load](PageLoader& loader) { loader.webPageReceiveResponse(load); });
    });
}

void PageLoader::webPageReceiveResponse(const Load& load) {
    if (provisionalLoad != load) return;
    load->hasOpenQuestion = true;
    post([load](PageLoader& loader) { loader.decidePolicyForResponse(load); });
}

void PageLoader::webPageReceivedResponsePolicyDecision(const Load& load, bool use) {
    if (provisionalLoad != load) return;
    load->hasOpenQuestion = false;
    if (!use) return webPageEndProvisionalLoad(InterruptedForPolicyChangeError());
    if (load->usesNetwork) {
        if (!load->response.IsInterim()) RequireShownType(*load);
        return askNetworkProcess([load](PageLoader&) {
            if (load->transfer) load->transfer->Continue();
        });
    }
    askNetworkProcess([load](PageLoader& network) {
        if (network.provisionalLoad != load) return;
        auto file = ReadLocalFile(load->source.url, kPageLoad);
        load->source.bytes = std::move(file.bytes);
        network.postToWebPage([load, error = std::move(file.error)](PageLoader& loader) { loader.webPageReceiveFile(load, error); });
    });
}

void PageLoader::webPageReceiveFile(const Load& load, const std::optional<LoadError>& error) {
    if (provisionalLoad != load) return;
    if (error) return webPageEndProvisionalLoad(*error);
    RequireShownType(*load);
    webPageReadSource(*load);
    if (!load->source.bytes.empty()) post([progress = load->progress.Receive(load->source.bytes.size())](PageLoader& loader) { loader.didChangeProgress(*progress); });
    webPageShowDocument(load);
}

void PageLoader::webPageReadSource(DocumentLoad& load) const {
    load.source.isMarkup = load.mimeType == "text/html";
    load.source.mimeType.assign(load.mimeType.begin(), load.mimeType.end());
    load.settings = documentSettings();
    ReadContent(load, kPageLoad);
    load.readLength = load.source.bytes.size();
}

void PageLoader::webPageCommitDocument(const Load& load) {
    load->type = webPageLoadType;
    const auto& userContent = static_cast<const UserContentController&>(*page.configuration->userContentController);
    if (!userContent.userScripts.empty()) NotImplemented_nid_no_patch("NKWebKit page load: user scripts");
    for (const auto& sheet : userContent.userStyleSheets) CheckStyle(sheet->source, "NKWebKit page load: a user style sheet");
    if (auto current = documentSettings(); current != load->settings) {
        load->settings = std::move(current);
        ReadContent(*load, kPageLoad);
    }
    RequireEncoding(*load, kPageLoad);
    const bool showsOwnPage = link->document && !link->document->IsAlternate();
    const bool mayCachePage = showsOwnPage && (load->type == LoadType::Standard || (load->type == LoadType::BackForward && provisionalItem.Get() != currentItem.Get()));
    if (!mayCachePage) webPageSavePolicyOfItem();
    else if (currentItem) currentItem->processWithCachedPage = process;
    provisionalLoad = nullptr;
    const bool isFirstPage = !link->document;
    link->Show(load);
    if (currentItem && ((load->type == LoadType::BackForward && provisionalItem) || load->AddsItem())) webPageSaveScaleOfItem();
    if (provisionalItem && (load->type == LoadType::BackForward || (load->IsAlternate() && load->SavesScaleOfItem()))) currentItem = std::exchange(provisionalItem, nullptr);
    if (load->AddsItem()) {
        SessionItem state;
        state.processIdentifier = process->objectIdentifier;
        state.itemIdentifier = ++process->lastItemIdentifier;
        StartItem(state, *load);
        currentItem = Make<BackForwardListItem>(std::move(state));
        currentItem->lastProcess = process;
        post([item = currentItem](PageLoader& loader) {
            item->resourceDirectory = loader.currentResourceDirectory();
            static_cast<BackForwardList&>(*loader.page.backForwardList).AddItem(item);
        });
    }
    if (load->AddsItem() || (load->type == LoadType::BackForward && isFirstPage && !load->url.empty())) {
        post([load](PageLoader& loader) { loader.didNavigateWithNavigationData(load->requestURL, load->url, load->firstForm); });
        if (load->readsAddress && load->url != load->requestURL) post([load](PageLoader& loader) { loader.didPerformServerRedirect(load); });
    }
    if (load->type != LoadType::Standard && currentItem) {
        if (load->type != LoadType::BackForward) currentItem->processWithCachedPage.reset();
        if (load->SavesScaleOfItem()) webPageSaveScaleOfItem();
        if (!load->IsAlternate()) post([item = currentItem, load](PageLoader&) {
            if (item->Address() != load->requestURL) {
                const auto policy = item->state.externalURLsPolicy;
                StartItem(item->state, *load);
                item->unsentPolicy = std::exchange(item->state.externalURLsPolicy, policy);
            }
            load->fields.form.SaveIn(item->state.mainFrame);
        });
    }
    if (load->usesNetwork && !load->readsAddress && load->source.bytes.empty()) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    post([load](PageLoader& loader) { loader.didCommitLoad(load); });
    if (load->type == LoadType::Standard) webPageSetPageScaleFactor(1.0);
}

void PageLoader::webPageSavePolicyOfItem() {
    if (!currentItem || !link->document) return;
    post([item = currentItem, shown = link->document](PageLoader&) {
        if (WithoutFragment(item->Address().value_or(std::string())) == WithoutFragment(shown->CurrentURL()))
            item->state.externalURLsPolicy = static_cast<std::uint8_t>(shown->externalAddresses);
    });
}

void PageLoader::webPageSaveScaleOfItem() {
    currentItem->pageScaleFactor = webPageScaleFactor;
    post([item = currentItem, scale = webPageScaleFactor](PageLoader&) {
        item->state.mainFrame.pageScaleFactor = scale;
        item->SendPolicy();
    });
}

void PageLoader::webPageShowDocument(const Load& load) {
    if (provisionalLoad != load) return;
    webPageCommitDocument(load);
    if (!load->content.decoded.isReadAtEnd) webPageTellWhatParsingFinds(load);
    if (load->usesNetwork && !load->source.bytes.empty()) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    webPageTellWhatParsingFinds(load);
    webPageFinishDocument(load);
    webPageTellTitle(load);
}

void PageLoader::webPageFinishDocument(const Load& load) {
    post([load](PageLoader& loader) { loader.didFinishDocumentLoad(load); });
    post(&PageLoader::didReachLayoutMilestone);
    webPageRestorePageScaleFactor(*load);
    post(&PageLoader::didFinishProgress);
    post([load](PageLoader& loader) { loader.didFinishLoad(load); });
}

void PageLoader::webPageTellWhatParsingFinds(const Load& load) {
    const auto tellInsecureContent = [&](Dom::InsecureContent shown) {
        if (load->content.insecureContent == shown) post(&PageLoader::didDisplayInsecureContent);
    };
    tellInsecureContent(Dom::InsecureContent::ShownBeforeTitle);
    if (ProgramWebKitVersion() == WebKitVersion::V610) webPageTellTitle(load);
    tellInsecureContent(Dom::InsecureContent::ShownAfterTitle);
}

void PageLoader::webPageTellTitle(const Load& load) {
    if (!load->content.title || load->isTitleArriving || std::exchange(load->hasToldTitle, true)) return;
    if (ProgramWebKitVersion() == WebKitVersion::V610) return webPageUpdateTitle(load);
    loadWithWaitingTitle = load;
    postToWebPage(&PageLoader::webPageTellWaitingTitle);
}

void PageLoader::webPageSetPageScaleFactor(double scale) {
    if (scale == webPageScaleFactor) return;
    webPageScaleFactor = static_cast<float>(scale);
    post([scale](PageLoader& loader) { loader.page.pageScaleFactor = scale; });
}

void PageLoader::webPageRestorePageScaleFactor(const DocumentLoad& load) {
    if ((load.type != LoadType::BackForward && !IsReload(load.type)) || !currentItem || !currentItem->pageScaleFactor) return;
    webPageScaleFactor = *currentItem->pageScaleFactor;
    post([scale = webPageScaleFactor](PageLoader& loader) { loader.page.pageScaleFactor = scale; });
}

void PageLoader::webPageTellWaitingTitle() {
    if (const auto load = std::exchange(loadWithWaitingTitle, nullptr)) webPageUpdateTitle(load);
}

void PageLoader::webPageUpdateTitle(const Load& load) {
    if (link->document != load) return;
    const auto itemTitleLength = ProgramWebKitVersion() == WebKitVersion::V616 ? kMaximumTitleLength : load->content.title->size();
    if (currentItem) post([item = currentItem, title = load->content.title->substr(0, itemTitleLength)](PageLoader&) {
        item->state.title = ToSessionText(title);
        item->SendPolicy();
    });
    post([load](PageLoader& loader) { loader.didUpdateHistoryTitle(load); });
    post([load](PageLoader& loader) { loader.didReceiveTitle(load->content.title->substr(0, kMaximumTitleLength)); });
}

}  // namespace NKWebKit
