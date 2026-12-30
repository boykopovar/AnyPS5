// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicy.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyResponseHeaders.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/csp/ContentSecurityPolicyClient.h
/*
 * Copyright (C) 2011 Google, Inc. All rights reserved.
 * Copyright (C) 2013-2018 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY GOOGLE INC. ``AS IS'' AND ANY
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
 */
/*
 * Copyright (C) 2016 Apple Inc. All rights reserved.
 * Copyright (C) 2018 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/ContentSecurityPolicyExports.hpp"

#include "prx/libSceNKWebKit/include/LegacyExports.hpp"
#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/include/UrlParserExports.hpp"
#include "prx/libSceNKWebKit/include/WtfValueExports.hpp"
#include "prx/libSceNKWebKit/src/ContentPolicyText.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/LegacyResourceRequestAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace {

using NKWebKit::CheckedGuest;
using NKWebKit::ProgramBuiltBefore;
using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;
using NKWebKit::ContentPolicy::Cursor;
using NKWebKit::ContentPolicy::Directive;
using NKWebKit::ContentPolicy::HeaderType;
using NKWebKit::ContentPolicy::IsSpace;
using NKWebKit::ContentPolicy::ReadPolicy;
using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::ContentSecurityPolicy;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyClient;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyHead;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders;
using NKWebKit::WebCoreAbi::ContentSecurityPolicySdk300;
using NKWebKit::WebCoreAbi::ContentSecurityPolicySdk500;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyState;
using NKWebKit::WebCoreAbi::LegacyResourceRequestBase;
using NKWebKit::WebCoreAbi::ResourceRequestBase;
using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::URL;
using ProgramURL = NKWebKit::NetworkAbi::URL;

template<typename TFunction>
const void* Slot(TFunction function) {
    return reinterpret_cast<const void*>(function);
}

template<std::size_t TCount>
struct ClientTable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    std::array<const void*, TCount> slots;
};

const ClientTable<6> ClientTableBefore616{0, nullptr, {Slot(&_ZN7WebCore27ContentSecurityPolicyClient26willSendCSPViolationReportERNS_7CSPInfoE), Slot(&_ZN7WebCore27ContentSecurityPolicyClientD1Ev), Slot(&_ZN7WebCore27ContentSecurityPolicyClientD0Ev), Slot(&__cxa_pure_virtual_nid_postfix), Slot(&__cxa_pure_virtual_nid_postfix), Slot(&__cxa_pure_virtual_nid_postfix)}};
const ClientTable<4> ClientTable616{0, nullptr, {Slot(&__cxa_pure_virtual_nid_postfix), Slot(&_ZN7WebCore27ContentSecurityPolicyClientD1Ev), Slot(&_ZN7WebCore27ContentSecurityPolicyClientD0Ev), Slot(&__cxa_pure_virtual_nid_postfix)}};

void ConstructClient(ContentSecurityPolicyClient* self, const char* function) {
    CheckedGuest(self, function).table = ProgramWebKitVersion() == WebKitVersion::V616 ? ClientTable616.slots.data() : ClientTableBefore616.slots.data();
}

void ConstructResponseHeaders(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response, const char* function) {
    ContentSecurityPolicyResponseHeaders headers;
    const auto add = [&](HTTPHeaderName name, HeaderType type) {
        String text = _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(response, name);
        if (text.impl && text.impl->length) headers.headers.Append({std::move(text), type});
    };
    add(HTTPHeaderName::ContentSecurityPolicy, HeaderType::Enforce);
    add(HTTPHeaderName::ContentSecurityPolicyReportOnly, HeaderType::Report);
    headers.httpStatusCode = _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(response);
    std::construct_at(&CheckedGuest(self, function), std::move(headers));
}

template<typename TOperation>
decltype(auto) WithPolicy(void* self, const char* function, TOperation operation) {
    constexpr std::uint32_t sdk500 = 0x05000000;
    switch (ProgramWebKitVersion()) {
        case WebKitVersion::V610:
            if (ProgramBuiltBefore(sdk500)) return operation(CheckedGuest(static_cast<ContentSecurityPolicySdk300*>(self), function));
            return operation(CheckedGuest(static_cast<ContentSecurityPolicySdk500*>(self), function));
        case WebKitVersion::V613:
            return operation(CheckedGuest(static_cast<ContentSecurityPolicy*>(self), function));
        default:
            NotImplemented_nid_no_patch(function);
    }
}

class ProgramPolicyHost final : public NKWebKit::ContentPolicy::IPolicyHost {
public:
    ProgramPolicyHost(ContentSecurityPolicyHead& head, ContentSecurityPolicyState& state)
        : m_head(head), m_state(state) {}

    void AddConsoleMessage(const String& message) override {
        using AddConsoleMessageFunction = void APS5_VABI(ContentSecurityPolicyClient* self, std::uint8_t source, std::uint8_t level, const String* message, unsigned long long requestIdentifier);
        constexpr std::size_t addConsoleMessageSlot = 3;
        constexpr std::uint8_t securitySource = 8;
        constexpr std::uint8_t errorLevel = 2;
        ContentSecurityPolicyClient* const client = m_head.client;
        if (!m_state.isReportingEnabled || !client) return;
        reinterpret_cast<AddConsoleMessageFunction*>(const_cast<void*>(client->table[addConsoleMessageSlot]))(client, securitySource, errorLevel, &message, 0);
    }
    void EnforceSandboxFlags(std::uint32_t flags) override { m_state.sandboxFlags |= flags; }
    void UpgradeInsecureRequests() override { m_state.shouldUpgradeInsecureRequests = true; }

private:
    ContentSecurityPolicyHead& m_head;
    ContentSecurityPolicyState& m_state;
};

class ReportingScope {
public:
    ReportingScope(std::uint8_t& isReportingEnabled, bool shouldReport)
        : m_isReportingEnabled(isReportingEnabled), m_previous(std::exchange(isReportingEnabled, shouldReport)) {}
    ReportingScope(const ReportingScope&) = delete;
    ReportingScope& operator=(const ReportingScope&) = delete;
    ~ReportingScope() { m_isReportingEnabled = m_previous; }

private:
    std::uint8_t& m_isReportingEnabled;
    std::uint8_t m_previous;
};

template<typename TPolicy>
void ReceiveHeader(TPolicy& policy, const ContentSecurityPolicyResponseHeaders::Header& header) {
    ContentSecurityPolicyState& state = policy.state;
    state.referrer = {};
    state.httpStatusCode = 0;
    state.cachedResponseHeaders.Reset();

    ProgramPolicyHost host(policy.head, state);
    Cursor text(NKWebKit::WtfAbi::ViewOf(header.text.impl));
    if constexpr (requires { policy.isHeaderDelivered; }) {
        policy.isHeaderDelivered = true;
        text.SkipWhile(IsSpace);
    }
    while (!text.AtEnd()) {
        const unsigned start = text.Position();
        text.SkipUntil(',');
        state.policies.Append(ReadPolicy(text.From(start), header.type, host));
        text.Skip(',');
    }
}

void ReceiveHeaders(void* self, const ContentSecurityPolicyResponseHeaders& headers, String& referrer, bool shouldReport, const char* function) {
    WithPolicy(self, function, [&](auto& policy) {
        const ReportingScope reporting(policy.state.isReportingEnabled, shouldReport);
        for (const auto& header : headers.headers) ReceiveHeader(policy, header);
        policy.state.referrer = std::move(referrer);
        policy.state.httpStatusCode = headers.httpStatusCode;
    });
}

ContentSecurityPolicyResponseHeaders ResponseHeadersOf(ContentSecurityPolicyState& state) {
    if (!state.cachedResponseHeaders.HasValue()) {
        ContentSecurityPolicyResponseHeaders headers;
        headers.headers.Reserve(state.policies.Size());
        for (const auto& policy : state.policies) headers.headers.Append({policy->header, policy->type});
        headers.httpStatusCode = state.httpStatusCode;
        state.cachedResponseHeaders.Set(std::move(headers));
    }
    return state.cachedResponseHeaders.Value();
}

void ConstructPolicy(void* self, URL& protectedURL, ContentSecurityPolicyClient* client, const char* function) {
    WithPolicy(self, function, [&](auto& storage) {
        auto& policy = *std::construct_at(&storage);
        policy.head.client = client;
        policy.head.protectedURL.value = protectedURL;
        protectedURL.impl = nullptr;
    });
}

void DestroyPolicy(void* self, const char* function) {
    WithPolicy(self, function, [](auto& policy) { std::destroy_at(&policy); });
}

void UpgradeIfNeeded(void* self, URL& url, int requestType, const char* function) {
    constexpr int navigation = 2;
    const bool shouldUpgrade = WithPolicy(self, function, [](const auto& policy) { return policy.state.shouldUpgradeInsecureRequests != 0; });
    if (!shouldUpgrade || requestType == navigation) return;
    const auto replaceProtocol = [&](const char* protocol, std::string_view secureProtocol) {
        if (!_ZNK3WTF3URL10protocolIsEPKc(&url, protocol)) return false;
        _ZN3WTF3URL11setProtocolENS_10StringViewE(&url, StringView{secureProtocol.data(), static_cast<unsigned>(secureProtocol.size()), true});
        return true;
    };
    if (!replaceProtocol("http", "https")) replaceProtocol("ws", "wss");
}

void UpgradeRequest(void* self, LegacyResourceRequestBase& request, int requestType, const char* function) {
    ProgramURL url(request.url);
    UpgradeIfNeeded(self, url.value, requestType, function);
    std::swap(request.url, url.value);
    request.resourceRequestUpdated = true;
    request.platformRequestUpdated = false;
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientC2Ev(ContentSecurityPolicyClient* self) {
    ConstructClient(self, __func__);
}

void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientC2ERKS0_(ContentSecurityPolicyClient* self, const ContentSecurityPolicyClient*) {
    ConstructClient(self, __func__);
}

void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientD1Ev(ContentSecurityPolicyClient*) {}

void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientD0Ev(ContentSecurityPolicyClient*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response) {
    ConstructResponseHeaders(self, response, __func__);
}

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response) {
    ConstructResponseHeaders(self, response, __func__);
}

void APS5_VABI _ZN7WebCore21ContentSecurityPolicyC1EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(void* self, URL* protectedURL, ContentSecurityPolicyClient* client) {
    ConstructPolicy(self, CheckedGuest(protectedURL, __func__), client, __func__);
}

void APS5_VABI _ZN7WebCore21ContentSecurityPolicyC2EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(void* self, URL* protectedURL, ContentSecurityPolicyClient* client) {
    ConstructPolicy(self, CheckedGuest(protectedURL, __func__), client, __func__);
}

void APS5_VABI _ZN7WebCore21ContentSecurityPolicyD1Ev(void* self) {
    DestroyPolicy(self, __func__);
}

void APS5_VABI _ZN7WebCore21ContentSecurityPolicyD2Ev(void* self) {
    DestroyPolicy(self, __func__);
}

void APS5_VABI _ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE(void* self, const ContentSecurityPolicyResponseHeaders* headers, String* referrer, int reportParsingErrors) {
    ReceiveHeaders(self, CheckedGuest(headers, __func__), CheckedGuest(referrer, __func__), reportParsingErrors != 0, __func__);
}

ContentSecurityPolicyResponseHeaders APS5_VABI _ZNK7WebCore21ContentSecurityPolicy15responseHeadersEv(void* self) {
    return WithPolicy(self, __func__, [](auto& policy) { return ResponseHeadersOf(policy.state); });
}

bool APS5_VABI _ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv(void* self) {
    return WithPolicy(self, __func__, [](const auto& policy) {
        return std::ranges::any_of(policy.state.policies, [](const auto& entry) { return entry->Has(Directive::FrameAncestors); });
    });
}

void APS5_VABI _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERN3WTF3URLENS0_19InsecureRequestTypeE(void* self, URL* url, int requestType) {
    UpgradeIfNeeded(self, CheckedGuest(url, __func__), requestType, __func__);
}

void APS5_VABI _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERNS_15ResourceRequestENS0_19InsecureRequestTypeE(void* self, ResourceRequestBase* request, int requestType) {
    UpgradeRequest(self, CheckedGuest(reinterpret_cast<LegacyResourceRequestBase*>(request), __func__), requestType, __func__);
}

}
