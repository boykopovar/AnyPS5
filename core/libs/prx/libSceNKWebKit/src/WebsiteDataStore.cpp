// Derived from WebKit/WebKit/Source/WebKit/UIProcess/WebsiteData/WebsiteDataStore.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2014-2020 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKWebsiteDataStoreRef.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2015-2019 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/curl/WKWebsiteDataStoreRefCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKWebsiteDataStoreRefPlayStation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/include/PageLoadExports.hpp"
#include "prx/libSceNKWebKit/include/WebsiteDataStoreExports.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <utility>

namespace NKWebKit {

namespace {

std::atomic<bool> hasDefaultDataStore{false};

NetworkSessionSettings NewSession(bool isPersistent, const std::optional<std::u16string>& cookieFile) {
    static std::atomic<std::uint64_t> lastSession{kDefaultNetworkSession};
    return {++lastSession, isPersistent, cookieFile.value_or(std::u16string()), {}, {}};
}

bool CertificatesStartNetworkProcess() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t firstSdkVersion = 0x05000000;
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, ProgramParameters() + prosperoSdkVersionOffset, sizeof(sdkVersion));
    return ProgramWebKitVersion() == WebKitVersion::V610 && sdkVersion >= firstSdkVersion;
}

}  // namespace

WebsiteDataStore::WebsiteDataStore() : WebsiteDataStore(true) {}

WebsiteDataStore::WebsiteDataStore(bool isPersistent, const std::optional<std::u16string>& cookieFile) : session(NewSession(isPersistent, cookieFile)) {}

WebsiteDataStore::WebsiteDataStore(NetworkSessionSettings settings) : session(std::move(settings)) {}

WebsiteDataStore::~WebsiteDataStore() {
    const auto lock = LockNetworkState();
    if (cookieStore) cookieStore->dataStore = nullptr;
    const auto version = ProgramWebKitVersion();
    if (version == WebKitVersion::V613) ConnectToNetworkProcess();
    if (version != WebKitVersion::V610) NetworkProcessProxy::Default().RemoveSession(session.identifier);
    for (const auto* pool : ProcessPool::All()) {
        if (pool->networkProcess && session.identifier != kDefaultNetworkSession) pool->networkProcess->RemoveSession(session.identifier);
    }
}

HTTPCookieStore& WebsiteDataStore::CookieStore() {
    const auto lock = LockNetworkState();
    if (!cookieStore) cookieStore = Make<HTTPCookieStore>(*this);
    return *cookieStore;
}

NetworkProcessProxy& WebsiteDataStore::ConnectToNetworkProcess() const {
    auto& process = NetworkProcessProxy::Default();
    process.AddSession(session);
    return process;
}

std::vector<ProcessPool*> WebsiteDataStore::Contexts() const {
    std::vector<ProcessPool*> pools;
    std::ranges::copy_if(ProcessPool::All(), std::back_inserter(pools), [this](const ProcessPool* pool) { return pool->HasPagesOf(*this); });
    if (pools.empty()) std::ranges::copy_if(ProcessPool::All(), std::back_inserter(pools), [this](const ProcessPool* pool) { return pool->websiteDataStore.Get() == this; });
    return pools;
}

void WebsiteDataStore::SetProxy(NetworkProxy proxy) {
    const auto lock = LockNetworkState();
    session.proxy = std::move(proxy);
    tellNetworkProcesses([custom = session](NetworkProcess& process) { process.SetProxy(custom.identifier, custom.proxy); });
}

void WebsiteDataStore::SetAdditionalRootCertificates(std::string certificates) {
    const auto lock = LockNetworkState();
    session.additionalRootCertificates = std::move(certificates);
    if (CertificatesStartNetworkProcess()) {
        for (auto* pool : Contexts()) pool->EnsureNetworkProcess(this);
    }
    tellNetworkProcesses([custom = session](NetworkProcess& process) { process.SetAdditionalRootCertificates(custom.identifier, custom.additionalRootCertificates); });
}

void WebsiteDataStore::tellNetworkProcesses(const NetworkProcessProxy::Message& message) const {
    if (ProgramWebKitVersion() != WebKitVersion::V610) return ConnectToNetworkProcess().Send(message);
    for (const auto* pool : Contexts()) {
        if (pool->networkProcess) pool->networkProcess->Send(message);
    }
}

const Retained<Object>& DefaultWebsiteDataStore() {
    static const auto& store = *new const Retained<Object>(Make<WebsiteDataStore>(NetworkSessionSettings{}));
    hasDefaultDataStore = true;
    return store;
}

bool HasDefaultWebsiteDataStore() {
    return hasDefaultDataStore;
}

}  // namespace NKWebKit

extern "C" {

const void* APS5_VABI WKWebsiteDataStoreGetDefaultDataStore() {
    return NKWebKit::DefaultWebsiteDataStore().Get();
}

const void* APS5_VABI WKWebsiteDataStoreCreateNonPersistentDataStore() {
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::WebsiteDataStore>(false));
}

const void* APS5_VABI WKWebsiteDataStoreCreateWithConfiguration(const void* configurationRef) {
    if (!configurationRef) GuestFault_nid_no_patch(__func__);
    const auto* configuration = NKWebKit::Cast<NKWebKit::WebsiteDataStoreConfiguration>(configurationRef, __func__);
    return NKWebKit::ToRef(NKWebKit::Make<NKWebKit::WebsiteDataStore>(true, configuration->cookieStorageFile));
}

const void* APS5_VABI WKWebsiteDataStoreGetHTTPCookieStore(const void* dataStoreRef) {
    return &NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__)->CookieStore();
}

void APS5_VABI WKWebsiteDataStoreEnableDefaultNetworkProxySettings(const void* dataStoreRef) {
    NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__)->SetProxy({});
}

void APS5_VABI WKWebsiteDataStoreEnableCustomNetworkProxySettings(const void* dataStoreRef, const void* proxyURLRef, const void* ignoredHostsRef) {
    auto* dataStore = NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__);
    const auto* address = NKWebKit::CastOrNull<NKWebKit::URL>(proxyURLRef, __func__);
    const auto* ignoredHosts = NKWebKit::CastOrNull<NKWebKit::String>(ignoredHostsRef, __func__);
    dataStore->SetProxy(NKWebKit::CustomNetworkProxy(address ? address->text : std::string(), ignoredHosts ? ignoredHosts->Utf8() : std::string()));
}

void APS5_VABI WKWebsiteDataStoreDisableNetworkProxySettings(const void* dataStoreRef) {
    NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__)->SetProxy({});
}

void APS5_VABI WKWebsiteDataStoreSetAdditionalRootCA(const void* dataStoreRef, const void* rootCARef) {
    auto* dataStore = NKWebKit::Cast<NKWebKit::WebsiteDataStore>(dataStoreRef, __func__);
    const auto* rootCA = NKWebKit::CastOrNull<NKWebKit::String>(rootCARef, __func__);
    dataStore->SetAdditionalRootCertificates(rootCA ? rootCA->Utf8() : std::string());
}

}
