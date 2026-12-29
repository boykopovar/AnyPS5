// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebPageProxy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebFrameProxy.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebProcessPool.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/Shared/WebErrors.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/FrameLoader.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/DocumentLoader.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/WebProcessProxy.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/WebProcess/WebCoreSupport/WebLocalFrameLoaderClient.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/loader/PolicyChecker.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/RegistrableDomain.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
 * Copyright (C) 2010-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2017 Igalia S.L.
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/src/PageLoader.hpp"

#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/BackForwardList.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/DocumentReader.hpp"
#include "prx/libSceNKWebKit/src/FirstError.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/src/WtfLettersLiteral.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr std::size_t kMaximumTitleLength = 1000;
constexpr std::int32_t kErrorCancelled = 302;
constexpr std::uint32_t kTerminationRequestedByClient = 2;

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

struct RequestURL {
    WebCoreAbi::OwnedUrl url;
    std::string text;
    std::string scheme;
    std::string host;
    std::optional<std::uint16_t> port;
    bool isValid;
};

std::string Text(const WtfAbi::StringView& view) {
    std::u16string text;
    text.reserve(view.length);
    for (unsigned index = 0; index < view.length; ++index) text.push_back(WtfAbi::CodeUnitAt(view, index));
    return EncodeUtf8(text);
}

void RequireEncoding(const DocumentLoad& load, const char* caller) {
    if (load.source.isMarkup) RequireEncoding(load.content.decoded, load.settings, caller);
}

RequestURL ParseURL(const std::string& text) {
    const WtfAbi::URL base{};
    const WtfAbi::String input = _ZN3WTF6String8fromUTF8EPKh(reinterpret_cast<const unsigned char*>(text.c_str()));
    WebCoreAbi::OwnedUrl parsed;
    _ZN3WTF3URLC2ERKS0_RKNS_6StringEPKNS_15URLTextEncodingE(&parsed, &base, &input, nullptr);
    auto address = Text(WtfAbi::ViewOf(parsed.impl));
    auto scheme = Text(_ZNK3WTF3URL8protocolEv(&parsed));
    auto host = Text(_ZNK3WTF3URL4hostEv(&parsed));
    const auto port = WtfAbi::PortOf(parsed);
    const bool isValid = (parsed.bits & 1) != 0;
    return {std::move(parsed), std::move(address), std::move(scheme), std::move(host), port, isValid};
}

bool IsOfNetwork(const RequestURL& url) {
    return url.scheme == "http" || url.scheme == "https";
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

std::string_view WithoutFragment(std::string_view url) {
    return url.substr(0, url.find('#'));
}

ProcessPool& PoolOf(const Page& page) {
    return static_cast<ProcessPool&>(page.loader->Context());
}

Preferences& PreferencesOf(const Page& page) {
    return static_cast<Preferences&>(*page.preferences);
}

bool HasStyleSheets(const Object* userContent) {
    return userContent && !static_cast<const UserContentController*>(userContent)->userStyleSheets.empty();
}

void ThrowOnMainRunLoop(const FirstError& error) {
    if (error) DispatchOnMainRunLoop([error] { error.Throw(); });
}

void RunOnMainRunLoop(std::function<void()> task) {
    if (_ZN3WTF13isMainRunLoopEv()) task();
    else DispatchOnMainRunLoop(std::move(task));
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
        RunOnMainRunLoop([load] {
            LeavePage(*load);
            delete load;
        });
    }};
}

std::shared_ptr<WebCoreAbi::Settings> MakeSettings() {
    return {WebCoreAbi::CreateSettings().release(), [](WebCoreAbi::Settings* settings) { RunOnMainRunLoop([settings] { WebCoreAbi::SettingsRelease()(settings); }); }};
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

}  // namespace

WebProcess::~WebProcess() {
    FirstError error;
    error.Keep([this] { AnswerOpenQuestions(); });
    ThrowOnMainRunLoop(error);
}

std::uint64_t WebProcess::Ask(Answer answer) {
    const std::lock_guard lock(questionsMutex);
    openQuestions.emplace(++lastQuestion, std::move(answer));
    return lastQuestion;
}

void WebProcess::AnswerQuestion(std::uint64_t question) {
    if (!running) return;
    if (const auto asked = Locked(questionsMutex, [&] { return openQuestions.extract(question); })) asked.mapped()(true);
}

void WebProcess::End() {
    running = false;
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
}

void PageLoader::Link::Dispatch(std::shared_ptr<Link> link, std::function<void()> message) {
    DispatchOnMainRunLoop([link = std::move(link), message = std::move(message)] {
        link->heldMessages.push_back(message);
        link->DeliverHeldMessage();
    });
}

void PageLoader::Link::DeliverHeldMessage() {
    if (messageHolds || heldMessages.empty()) return;
    const auto message = std::move(heldMessages.front());
    heldMessages.pop_front();
    message();
}

void PageLoader::Link::Release(const std::shared_ptr<Link>& link) {
    if (--link->messageHolds) return;
    for (; link->pendingDeliveries < link->heldMessages.size(); ++link->pendingDeliveries) {
        DispatchOnMainRunLoop([link] {
            --link->pendingDeliveries;
            link->DeliverHeldMessage();
        });
    }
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
    : page(page), pageLoadState(page), process(std::move(process)), isAttachedToProcess(this->process->running), link(std::make_shared<Link>(Link{&page, nullptr})) {
    this->process->pages.push_back(&page);
    static_cast<PageGroup&>(*page.configuration->pageGroup).pages.push_back(&page);
    page.preferences = page.configuration->preferences;
    PreferencesOf(page).AddPage(*this);
    page.inspector = Make<Inspector>();
    page.inspector->page = &page;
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
    process = std::make_shared<WebProcess>();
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
    const auto request = ParseURL(baseURL);
    if (request.scheme == "javascript") NotImplemented_nid_no_patch((std::string(function) + ": a javascript base address").c_str());
    const bool isMarkup = EqualsLetters(mimeType, "text/html");
    if (!isMarkup && !EqualsLetters(mimeType, "text/plain"))
        NotImplemented_nid_no_patch((std::string(function) + ": the MIME type \"" + mimeType + "\"").c_str());
    if (page.customTextEncodingName && !page.customTextEncodingName->empty())
        NotImplemented_nid_no_patch((std::string(function) + ": a custom text encoding").c_str());

    auto load = MakeLoad();
    load->url = request.text;
    load->mimeType = mimeType;
    load->source = {data, encoding ? *encoding : std::u16string(), {}, isMarkup, std::u16string(mimeType.begin(), mimeType.end())};
    load->settings = documentSettings();
    load->usesNetwork = IsOfNetwork(request);
    const bool isOnMainRunLoop = _ZN3WTF13isMainRunLoopEv();
    if (isOnMainRunLoop) {
        if (!hasRunningProcess()) startSettings();
        load->pageSettings = settings;
        Read(*load, baseURL, function);
    }

    const MessageHold hold({link});
    if (!hasRunningProcess()) launchProcess(function);
    const bool isRead = isOnMainRunLoop && load->pageSettings == settings;
    load->pageSettings = settings;
    load->navigation = Make<Navigation>(++lastNavigationID);

    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetPendingAPIRequest({lastNavigationID, baseURL});
    post([load = Load(std::move(load)), address = std::move(baseURL), isRead, function](PageLoader& loader) {
        if (!isRead) Read(*load, address, function);
        loader.webPageLoadData(load);
    });
}

void PageLoader::StopLoading() {
    if (hasRunningProcess()) post(&PageLoader::webPageStopLoading);
}

void PageLoader::FocusMainFrame() {
    post([](PageLoader& loader) {
        if (!loader.page.focusedFrame) loader.page.focusedFrame = loader.page.mainFrame;
    });
}

void PageLoader::Close() {
    if (page.isClosed) return;
    page.isClosed = true;
    page.inspector->page = nullptr;
    if (page.backForwardList) static_cast<BackForwardList&>(*page.backForwardList).attached = false;
    disconnectFrame();
    FirstError error;
    error.Keep([this] { endQuestions(); });
    loaderClient.reset();
    navigationClient = {};
    page.focusedFrame = nullptr;
    const std::size_t shutdownPreventingScope = ProgramWebKitVersion() == WebKitVersion::V610 ? 0 : 1;
    process->shutdownPreventingScopes += shutdownPreventingScope;
    DispatchOnMainRunLoop([closing = process, link = link, shutdownPreventingScope] {
        if (link->page) link->page->loader->isWebPageClosed = true;
        DispatchOnMainRunLoop([link] {
            DispatchOnMainRunLoop([link] {
                link->ForgetDocuments();
            });
        });
        closing->shutdownPreventingScopes -= shutdownPreventingScope;
        closing->MaybeShutDown();
    });
    leaveProcess();
    if (page.configuration) page.configuration->relatedPage = nullptr;
    error.Throw();
}

void PageLoader::Terminate() {
    const auto ended = process;
    if (!ended->running) return;
    const auto protectedPage = Retained<Page>::Share(&page);
    std::vector<Retained<Page>> pages;
    std::vector<std::shared_ptr<Link>> links;
    for (auto* attached : ended->pages) {
        pages.push_back(Retained<Page>::Share(attached));
        links.push_back(attached->loader->link);
    }

    const MessageHold hold(std::move(links));
    FirstError error;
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
            preferences.GetBool(u"NeedsStorageAccessFromFileURLsQuirk"), static_cast<WebCoreAbi::StorageBlockingPolicy>(preferences.GetUInt32(u"StorageBlockingPolicy"))}};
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
    dispatchInOrder([settings = settings, sender = std::weak_ptr(process), change = std::move(change)] {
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
        if (!hasRunningProcess()) return answer(false);
        const auto question = Locked(questionsMutex, [&] {
            openQuestions.push_back({++lastQuestion, std::move(answer), endsWithCommit});
            return lastQuestion;
        });
        return post([question](PageLoader& loader) {
            loader.post([question](PageLoader& answering) { answering.answerQuestion(question, true); });
        });
    }
    if (!process->running) return DispatchOnMainRunLoop([answer = std::move(answer)] { answer(false); });
    const auto question = process->Ask(std::move(answer));
    if (isWebPageClosed) return;
    dispatchInOrder([link = link, asked = std::weak_ptr(process), question] {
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
    if (shown && shown->process == process) {
        dispatchInOrder([shown = shown->link, userContent = shown->page.configuration->userContentController, read] {
            *read = {shown->document, shown->page ? shown->page->loader->provisionalLoad : nullptr, shown->emptyDocument, HasStyleSheets(userContent.Get())};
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

bool PageLoader::hasRunningProcess() const {
    return !page.isClosed && isAttachedToProcess;
}

bool PageLoader::HasReadableWebPage() const {
    if (ProgramWebKitVersion() == WebKitVersion::V610) return hasRunningProcess();
    return process->running && !process->pages.empty() && !isWebPageClosed;
}

void PageLoader::dispatchInOrder(std::function<void()> message) {
    Link::Dispatch(link, std::move(message));
}

void PageLoader::post(std::function<void(PageLoader&)> message) {
    dispatchInOrder([link = link, sender = std::weak_ptr(process), message = std::move(message)] {
        const auto sending = sender.lock();
        if (!link->page || link->page->isClosed || !sending || !sending->running) return;
        const auto protectedPage = Retained<Page>::Share(link->page);
        message(*protectedPage->loader);
    });
}

void PageLoader::postByWayOfNetworkProcess(std::function<void(PageLoader&)> message) {
    if (ProgramWebKitVersion() != WebKitVersion::V616) return post(std::move(message));
    post([message = std::move(message)](PageLoader& loader) { loader.post(message); });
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
        pool.webProcesses.push_back(launched);
        DispatchOnMainRunLoop([launching = std::weak_ptr(launched)] {
            const auto process = launching.lock();
            if (process && process->running) process->identifier = NextProcessIdentifier();
        });
    }
    if (process != launched) leaveProcess();
    auto previous = std::exchange(process, std::move(launched));
    FirstError error;
    if (previous.use_count() == 1) error.Keep([&previous] { previous->AnswerOpenQuestions(); });
    previous = nullptr;
    if (page.isClosed) return error.Throw();
    const bool hasJoined = std::ranges::find(process->pages, &page) != process->pages.end();
    if (!hasJoined) process->pages.push_back(&page);
    isAttachedToProcess = true;
    if (!hasJoined) InitializeWebPage();
    page.inspector->page = &page;
    error.Keep([this] { pageLoadState.DidSwapWebProcesses(); });
    error.Throw();
}

void PageLoader::leaveProcess() {
    const auto left = process;
    std::erase(left->pages, &page);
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
    isAttachedToProcess = false;
    page.activeDOMObjectsAndAnimationsSuspended = false;
    page.mainFrame = nullptr;
    page.focusedFrame = nullptr;
    page.inspector->page = nullptr;
    settings = nullptr;
    RunOnMainRunLoop([link = link] { link->ForgetDocuments(); });
    FirstError error;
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

bool PageLoader::swapsProcess(const DocumentLoad& load) const {
    const auto& configuration = *PoolOf(page).configuration;
    const bool swapsOnNavigation = configuration.processSwapsOnNavigationFromClient.value_or(configuration.processSwapsOnNavigationFromExperimentalFeatures);
    if (!swapsOnNavigation || !process->hasCommittedLoad) return false;

    const auto target = ParseURL(load.url);
    if (target.scheme == "about" || target.scheme == "data") return false;
    if (load.isBlobOfShownDocument) return false;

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

void PageLoader::setUpPolicyListener(const Load& load, FramePolicyListener& listener) {
    if (activeListener) activeListener->Answer(FramePolicyListener::Decision::Ignore);
    activeListener = Retained<FramePolicyListener>::Share(&listener);
    listener.completionHandler = [link = link, load](FramePolicyListener& answered) {
        const MessageHold hold({link});
        const auto protectedPage = Retained<Page>::Share(link->page);
        const auto protectedListener = Retained<FramePolicyListener>::Share(&answered);
        auto& loader = *protectedPage->loader;
        loader.receivedPolicyDecision(load, answered);
        if (loader.activeListener.Get() == &answered) loader.activeListener = nullptr;
    };
}

void PageLoader::receivedPolicyDecision(const Load& load, const FramePolicyListener& listener) {
    if (!hasRunningProcess()) return;
    using Decision = FramePolicyListener::Decision;
    if (listener.decision == Decision::Download) NotImplemented_nid_no_patch("WKFramePolicyListenerDownload: a page load");
    const bool use = listener.decision == Decision::Use || listener.decision == Decision::UseInNewProcess;
    if (use && !PoolOf(page).usesSingleWebProcess) {
        if (listener.decision == Decision::UseInNewProcess) NotImplemented_nid_no_patch("WKFramePolicyListenerUseInNewProcess: a page load");
        const auto* policies = static_cast<const WebsitePolicies*>(listener.policies.Get());
        if (policies && policies->websiteDataStore && policies->websiteDataStore.Get() != page.configuration->websiteDataStore.Get())
            NotImplemented_nid_no_patch("WKFramePolicyListenerUseWithPolicies: another website data store");
        if (swapsProcess(*load)) NotImplemented_nid_no_patch("WKFramePolicyListenerUse: a process swap on navigation");
    }

    const PageLoadState::Transaction transaction(pageLoadState);
    if (!use && load->navigation->navigationID == pageLoadState.PendingAPIRequestID()) pageLoadState.ClearPendingAPIRequest();
    const auto answer = [load, use](PageLoader& loader) { loader.webPageReceivedPolicyDecision(load, use); };
    if (use) postByWayOfNetworkProcess(answer);
    else post(answer);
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
    if (load->url != pageLoadState.PendingAPIRequestURL()) pageLoadState.ClearPendingAPIRequest();

    const auto action = Make<NavigationAction>();
    const auto listener = Make<FramePolicyListener>();
    setUpPolicyListener(load, *listener);
    if (navigationClient.decidePolicyForNavigationAction)
        navigationClient.decidePolicyForNavigationAction(&page, action.Get(), listener.Get(), nullptr, navigationClient.base.clientInfo);
    else
        listener->Answer(FramePolicyListener::Decision::Use);
}

void PageLoader::didStartProgress() {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidStartProgress();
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
    pageLoadState.ClearPendingAPIRequest();
    NoteSite(*process, ParseURL(load->url));
    pageLoadState.DidStartProvisionalLoad(load->url);
    const auto frame = page.mainFrame;
    frame->loadState = kFrameProvisional;
    frame->provisionalURL = Make<URL>(load->url);

    pageLoadState.CommitChanges();
    if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didStartProvisionalLoadForFrame, frame);
    else callNavigationClient(&WKPageNavigationClientV0::didStartProvisionalNavigation, load);
}

void PageLoader::didFailProvisionalLoad(const Load& load) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.DidFailProvisionalLoad();
    const auto frame = page.mainFrame;
    frame->loadState = kFrameFinished;
    frame->provisionalURL = nullptr;

    pageLoadState.CommitChanges();
    const auto error = Make<Error>(u"WebKitErrorDomain", kErrorCancelled, u"Load request cancelled", load->url);
    if (loaderClient) {
        if (loaderClient->didFailProvisionalLoadWithErrorForFrame)
            loaderClient->didFailProvisionalLoadWithErrorForFrame(&page, frame.Get(), error.Get(), nullptr, loaderClient->base.clientInfo);
    } else if (navigationClient.didFailProvisionalNavigation) {
        navigationClient.didFailProvisionalNavigation(&page, load->navigation.Get(), error.Get(), nullptr, navigationClient.base.clientInfo);
    }
}

void PageLoader::didCommitLoad(const Load& load) {
    process->hasCommittedLoad = true;
    if (!load->url.starts_with("about:")) process->hasCommittedLoadBesidesAbout = true;
    const PageLoadState::Transaction transaction(pageLoadState);
    const auto certificateInfo = ProgramWebKitVersion() == WebKitVersion::V616 ? nullptr : Make<CertificateInfo>();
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
    if (page.view && frame->page) page.view->pageScaleFactor = 1.0;

    error.Throw();
    pageLoadState.CommitChanges();
    if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didCommitLoadForFrame, frame);
    else callNavigationClient(&WKPageNavigationClientV0::didCommitNavigation, load);
}

void PageLoader::didFinishDocumentLoad(const Load& load) {
    callNavigationClient(&WKPageNavigationClientV0::didFinishDocumentLoad, load);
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
        if (loaderClient) callLoaderClient(&WKPageLoaderClientV0::didFinishLoadForFrame, frame);
        else callNavigationClient(&WKPageNavigationClientV0::didFinishNavigation, load);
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

void PageLoader::didReceiveTitle(const std::u16string& title) {
    const PageLoadState::Transaction transaction(pageLoadState);
    pageLoadState.SetTitle(title);
    page.mainFrame->title = Make<String>(title);
    pageLoadState.CommitChanges();
}

void PageLoader::webPageLoadData(const Load& load) {
    const auto& shown = link->document;
    if (shown && load->url.find('#') != std::string::npos && WithoutFragment(load->url) == WithoutFragment(shown->url))
        NotImplemented_nid_no_patch("NKWebKit page load: a fragment of the address the page shows");
    load->isBlobOfShownDocument = shown && IsBlobOf(ParseURL(load->url), ParseURL(shown->url));
    Drop(policyLoad);
    policyLoad = load;
    webPageCancelProvisionalLoad();
    post([load](PageLoader& loader) { loader.decidePolicyForNavigationAction(load); });
}

void PageLoader::webPageStopLoading() {
    Drop(policyLoad);
    webPageCancelProvisionalLoad();
}

void PageLoader::webPageCancelProvisionalLoad() {
    const auto load = provisionalLoad;
    if (!load) return;
    Drop(provisionalLoad);
    if (load->usesNetwork) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    post([load](PageLoader& loader) { loader.didFailProvisionalLoad(load); });
    post(&PageLoader::didFinishProgress);
}

void PageLoader::webPageReceivedPolicyDecision(const Load& load, bool use) {
    if (policyLoad != load) return;
    if (!use) return Drop(policyLoad);
    policyLoad = nullptr;
    provisionalLoad = load;
    post(&PageLoader::didStartProgress);
    post([load](PageLoader& loader) { loader.didStartProvisionalLoad(load); });
    if (load->usesNetwork) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(true); });
    post([load](PageLoader& loader) { loader.webPageLoadSubstituteData(load); });
}

void PageLoader::webPageLoadSubstituteData(const Load& load) {
    if (provisionalLoad != load) return;
    const auto& userContent = static_cast<const UserContentController&>(*page.configuration->userContentController);
    if (!userContent.userScripts.empty()) NotImplemented_nid_no_patch("NKWebKit page load: user scripts");
    for (const auto& sheet : userContent.userStyleSheets) CheckStyle(sheet->source, "NKWebKit page load: a user style sheet");
    if (auto current = documentSettings(); current != load->settings) {
        load->settings = std::move(current);
        ReadContent(*load, "NKWebKit page load");
    }
    RequireEncoding(*load, "NKWebKit page load");
    provisionalLoad = nullptr;
    link->Show(load);
    if (load->usesNetwork && load->source.bytes.empty()) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    post([load](PageLoader& loader) { loader.didCommitLoad(load); });
    const bool tellsTitleWhileParsing = ProgramWebKitVersion() == WebKitVersion::V610;
    const bool isReadAtEnd = load->content.decoded.isReadAtEnd;
    if (load->content.title && tellsTitleWhileParsing && !isReadAtEnd) webPageUpdateTitle(load);
    if (load->usesNetwork && !load->source.bytes.empty()) post([](PageLoader& loader) { loader.setNetworkRequestsInProgress(false); });
    if (load->content.title && tellsTitleWhileParsing && isReadAtEnd) webPageUpdateTitle(load);
    post([load](PageLoader& loader) { loader.didFinishDocumentLoad(load); });
    post(&PageLoader::didReachLayoutMilestone);
    post(&PageLoader::didFinishProgress);
    post([load](PageLoader& loader) { loader.didFinishLoad(load); });
    if (load->content.title && !tellsTitleWhileParsing) post([load](PageLoader& loader) { loader.webPageUpdateTitle(load); });
}

void PageLoader::webPageUpdateTitle(const Load& load) {
    if (link->document != load) return;
    post([load](PageLoader& loader) { loader.didReceiveTitle(load->content.title->substr(0, kMaximumTitleLength)); });
}

}  // namespace NKWebKit
