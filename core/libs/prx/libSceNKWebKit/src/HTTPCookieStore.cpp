// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/APIHTTPCookieStore.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/UIProcess/API/C/WKHTTPCookieStoreRef.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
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

// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKHTTPCookieStoreRefPlayStation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2020 Sony Interactive Entertainment Inc.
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

// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/neko/APIHTTPCookieStorePlayStation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2022 Sony Computer Entertainment Inc.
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
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libc/include/General.hpp"

#include <utility>

namespace NKWebKit {

HTTPCookieStore::HTTPCookieStore(WebsiteDataStore& dataStore)
    : dataStore(&dataStore), session(dataStore.session.identifier), heldDataStore(ProgramWebKitVersion() == WebKitVersion::V610 ? Retained<Object>::Share(&dataStore) : nullptr) {}

NetworkProcessProxy* HTTPCookieStore::networkProcess() const {
    if (ProgramWebKitVersion() != WebKitVersion::V610) return &dataStore->ConnectToNetworkProcess();
    const auto pools = dataStore->Contexts();
    return pools.empty() ? nullptr : &pools.front()->EnsureNetworkProcess();
}

void HTTPCookieStore::DeleteAllCookies(Completion completion) const {
    auto lock = LockNetworkState();
    if (!dataStore) {
        lock.unlock();
        return completion();
    }
    const bool waits = ProgramWebKitVersion() == WebKitVersion::V616;
    if (const auto* process = networkProcess()) {
        process->Send([owner = session, answer = waits ? completion : nullptr](NetworkProcess& receiver) {
            if (auto* const receiving = receiver.Session(owner)) receiving->DeleteAllCookies();
            if (answer) DispatchOnMainRunLoop(answer);
        });
    }
    if (!waits) DispatchOnMainRunLoop(std::move(completion));
}

void HTTPCookieStore::SetAcceptPolicy(CookieAcceptPolicy policy, Completion completion) const {
    auto lock = LockNetworkState();
    if (!dataStore) {
        lock.unlock();
        return completion();
    }
    const auto* process = networkProcess();
    if (!process) return DispatchOnMainRunLoop(std::move(completion));
    process->Send([owner = session, policy, answer = std::move(completion)](NetworkProcess& receiver) {
        receiver.SetAcceptPolicy(owner, policy);
        DispatchOnMainRunLoop(answer);
    });
}

void HTTPCookieStore::SetCookieForHostname(const std::string& hostname, const std::u16string& text, const char* function) const {
    const auto lock = LockNetworkState();
    const bool needsSession = ProgramWebKitVersion() == WebKitVersion::V616;
    if (needsSession && !NetworkProcessProxy::Default().HasSession(session)) return;
    if (!dataStore) GuestFault_nid_no_patch(function);
    const auto* process = networkProcess();
    if (!process) return;
    process->Send([owner = session, hostname, text](NetworkProcess& receiver) {
        if (auto* const receiving = receiver.Session(owner)) StoreCookieOfProgram(*receiving, hostname, text);
    });
}

}  // namespace NKWebKit

namespace {

NKWebKit::HTTPCookieStore::Completion CallOf(void* context, WKHTTPCookieStoreCallback callback) {
    return [context, callback] { if (callback) callback(context); };
}

NKWebKit::CookieAcceptPolicy PolicyOf(std::uint32_t policy) {
    using enum NKWebKit::CookieAcceptPolicy;
    return policy > static_cast<std::uint32_t>(ExclusivelyFromMainDocumentDomain) ? Always : static_cast<NKWebKit::CookieAcceptPolicy>(policy);
}

}  // namespace

extern "C" {

void APS5_VABI WKHTTPCookieStoreDeleteAllCookies(const void* cookieStoreRef, void* context, WKHTTPCookieStoreCallback callback) {
    NKWebKit::Cast<NKWebKit::HTTPCookieStore>(cookieStoreRef, __func__)->DeleteAllCookies(CallOf(context, callback));
}

void APS5_VABI WKHTTPCookieStoreSetHTTPCookieAcceptPolicy(const void* cookieStoreRef, std::uint32_t policy, void* context, WKHTTPCookieStoreCallback callback) {
    NKWebKit::Cast<NKWebKit::HTTPCookieStore>(cookieStoreRef, __func__)->SetAcceptPolicy(PolicyOf(policy), CallOf(context, callback));
}

void APS5_VABI WKHTTPCookieStoreSetCookieForHostname(const void* cookieStoreRef, const void* hostnameRef, const void* valueRef) {
    const auto* cookieStore = NKWebKit::Cast<NKWebKit::HTTPCookieStore>(cookieStoreRef, __func__);
    if (!hostnameRef || !valueRef) GuestFault_nid_no_patch(__func__);
    cookieStore->SetCookieForHostname(NKWebKit::Cast<NKWebKit::String>(hostnameRef, __func__)->Utf8(), NKWebKit::Cast<NKWebKit::String>(valueRef, __func__)->characters, __func__);
}

}
