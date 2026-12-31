// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebProcessPool.cpp@43f3e97af583e463b214bdee5b6277e568522d2e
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKContext.cpp@43f3e97af583e463b214bdee5b6277e568522d2e
/*
 * Copyright (C) 2010, 2011, 2012 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKCookieManager.cpp@43f3e97af583e463b214bdee5b6277e568522d2e
/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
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

// Derived from Source/WebKit/UIProcess/API/C/playstation/WKCookieManagerPlayStation.cpp in WebKit-300.zip of https://www.playstation.com/en-us/oss/ps5/webkit/
/*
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

#include "prx/libSceNKWebKit/include/WebsiteDataStoreExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/HttpCookies.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <utility>

namespace NKWebKit {

namespace {

const WebsiteDataStore& DataStoreOf(const Page& page) {
    return static_cast<const WebsiteDataStore&>(*page.configuration->websiteDataStore);
}

void RequireWebKit610(const char* function) {
    if (ProgramWebKitVersion() != WebKitVersion::V610) NotImplemented_nid_no_patch((std::string(function) + ": a program for 6.00 or later").c_str());
}

}  // namespace

ProcessPool::ProcessPool(Retained<ProcessPoolConfiguration> config) : configuration(std::move(config)) {
    const auto lock = LockNetworkState();
    if (ProgramWebKitVersion() == WebKitVersion::V610 && HasDefaultWebsiteDataStore()) websiteDataStore = DefaultWebsiteDataStore();
    All().push_back(this);
}

ProcessPool::~ProcessPool() {
    const auto lock = LockNetworkState();
    std::erase(All(), this);
    if (cookieManager) cookieManager->context = nullptr;
}

std::vector<ProcessPool*>& ProcessPool::All() {
    static auto& pools = *new std::vector<ProcessPool*>;
    return pools;
}

bool ProcessPool::HasPagesOf(const WebsiteDataStore& dataStore) const {
    if (unlaunchedProcess && std::ranges::any_of(unlaunchedProcess->pages, [&](const Page* page) { return &DataStoreOf(*page) == &dataStore; })) return true;
    return std::ranges::any_of(webProcesses, [&](const auto& candidate) {
        const auto process = candidate.lock();
        return process && !process->pages.empty() && process->websiteDataStore.Get() == &dataStore;
    });
}

Retained<Object> ProcessPool::PrimaryDataStore() {
    const auto lock = LockNetworkState();
    if (!websiteDataStore) websiteDataStore = DefaultWebsiteDataStore();
    return websiteDataStore;
}

void ProcessPool::AddSessionOf(const WebsiteDataStore& dataStore) const {
    const auto lock = LockNetworkState();
    if (networkProcess) networkProcess->AddSession(dataStore.session);
}

NetworkProcessProxy& ProcessPool::EnsureNetworkProcess(const WebsiteDataStore* requester) {
    const auto lock = LockNetworkState();
    if (networkProcess) {
        if (requester) AddSessionOf(*requester);
        return *networkProcess;
    }
    networkProcess = std::make_shared<NetworkProcessProxy>();
    NetworkSessionSettings settings;
    settings.cookieFile = configuration->cookieStoragePath.value_or(std::u16string());
    if (websiteDataStore) {
        const auto& primary = static_cast<const WebsiteDataStore&>(*websiteDataStore).session;
        settings.proxy = primary.proxy;
        settings.additionalRootCertificates = primary.additionalRootCertificates;
    }
    networkProcess->AddSession(settings);
    if (requester) AddSessionOf(*requester);
    if (unlaunchedProcess) addSessionsOf(*unlaunchedProcess);
    for (const auto& candidate : webProcesses) {
        if (const auto process = candidate.lock()) addSessionsOf(*process);
    }
    return *networkProcess;
}

void ProcessPool::addSessionsOf(const WebProcess& process) const {
    for (const auto* page : process.pages) AddSessionOf(DataStoreOf(*page));
}

}  // namespace NKWebKit

extern "C" {

const void* APS5_VABI WKContextGetCookieManager(const void* contextRef) {
    NKWebKit::RequireWebKit610(__func__);
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    const auto lock = NKWebKit::LockNetworkState();
    if (!pool->cookieManager) pool->cookieManager = NKWebKit::Make<NKWebKit::CookieManager>(pool);
    return pool->cookieManager.Get();
}

void APS5_VABI WKContextClearCachedCredentials(const void* contextRef) {
    NKWebKit::RequireWebKit610(__func__);
    const auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    const auto lock = NKWebKit::LockNetworkState();
    if (pool->networkProcess) pool->networkProcess->Send([](NKWebKit::NetworkProcess& process) { process.ClearLogins(); });
}

void APS5_VABI WKContextSetPrimaryWebsiteDataStore(const void* contextRef, const void* dataStoreRef) {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) return;
    auto* pool = NKWebKit::Cast<NKWebKit::ProcessPool>(contextRef, __func__);
    if (!dataStoreRef) GuestFault_nid_no_patch(__func__);
    const auto lock = NKWebKit::LockNetworkState();
    pool->websiteDataStore = NKWebKit::Retained<NKWebKit::Object>::Share(NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__));
}

void APS5_VABI WKCookieManagerSetCookieForHostname(const void* cookieManagerRef, const void* hostnameRef, const void* valueRef) {
    NKWebKit::RequireWebKit610(__func__);
    const auto* cookieManager = NKWebKit::Cast<NKWebKit::CookieManager>(cookieManagerRef, __func__);
    if (!hostnameRef || !valueRef) GuestFault_nid_no_patch(__func__);
    const auto lock = NKWebKit::LockNetworkState();
    if (!cookieManager->context) return;
    cookieManager->context->EnsureNetworkProcess().Send([hostname = NKWebKit::Cast<NKWebKit::String>(hostnameRef, __func__)->Utf8(), text = NKWebKit::Cast<NKWebKit::String>(valueRef, __func__)->characters](NKWebKit::NetworkProcess& process) {
        NKWebKit::StoreCookieOfProgram(*process.Session(NKWebKit::kDefaultNetworkSession), hostname, text);
    });
}

void APS5_VABI WKCookieManagerSetStorageAccessAPIEnabled(const void*, bool) {
    NKWebKit::RequireWebKit610(__func__);
}

}
