#pragma once

#include "prx/libSceNKWebKit/src/ContentPolicyReader.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfGrowableVector.hpp"
#include "prx/libSceNKWebKit/src/WtfOptionalAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace NKWebKit::WebCoreAbi {

struct ContentSecurityPolicyClient {
    const void* const* table;
};

struct ContentSecurityPolicyResponseHeaders {
    struct Header {
        WtfAbi::String text;
        ContentPolicy::HeaderType type;
    };

    WtfAbi::GrowableVector<Header> headers;
    int httpStatusCode{};
    bool isEmptyForMarkable{};

    ContentSecurityPolicyResponseHeaders() = default;
    ContentSecurityPolicyResponseHeaders(ContentSecurityPolicyResponseHeaders&&) noexcept = default;
    ContentSecurityPolicyResponseHeaders(const ContentSecurityPolicyResponseHeaders& other)
        : httpStatusCode(other.httpStatusCode), isEmptyForMarkable(other.isEmptyForMarkable) {
        headers.Reserve(other.headers.Size());
        for (const Header& header : other.headers) headers.Append(header);
    }
};

struct ContentSecurityPolicyHead {
    void* scriptExecutionContext{};
    ContentSecurityPolicyClient* client{};
    NetworkAbi::URL protectedURL;
};

struct ContentSecurityPolicyState {
    void* selfSource{};
    WtfAbi::String selfSourceProtocol;
    WtfAbi::GrowableVector<std::unique_ptr<ContentPolicy::Policy>> policies;
    WtfAbi::String evalDisabledMessage;
    WtfAbi::String webAssemblyDisabledMessage;
    WtfAbi::String referrer;
    std::uint32_t sandboxFlags{};
    std::uint8_t isInlineStyleAllowed{};
    std::uint8_t isReportingEnabled{true};
    std::uint8_t shouldUpgradeInsecureRequests{};
    std::uint8_t hasAPIPolicy{};
    int httpStatusCode{};
    std::uint32_t scriptHashAlgorithms{};
    std::uint32_t styleHashAlgorithms{};
    void* insecureNavigationRequestsToUpgrade{};
    WtfAbi::ProgramOptional<ContentSecurityPolicyResponseHeaders> cachedResponseHeaders;
};

struct ContentSecurityPolicySdk300 {
    ContentSecurityPolicyHead head;
    ContentSecurityPolicyState state;
};

struct ContentSecurityPolicySdk500 {
    ContentSecurityPolicyHead head;
    WtfAbi::ProgramOptional<NetworkAbi::URL> documentURL;
    ContentSecurityPolicyState state;
};

struct ContentSecurityPolicy {
    ContentSecurityPolicyHead head;
    WtfAbi::ProgramOptional<NetworkAbi::URL> documentURL;
    ContentSecurityPolicyState state;
    bool isHeaderDelivered{};
};

static_assert(sizeof(ContentSecurityPolicyClient) == 8);
static_assert(sizeof(ContentSecurityPolicyResponseHeaders::Header) == 16);
static_assert(sizeof(ContentSecurityPolicyResponseHeaders) == 24);
static_assert(offsetof(ContentSecurityPolicyResponseHeaders, httpStatusCode) == 16);
static_assert(offsetof(ContentSecurityPolicyResponseHeaders, isEmptyForMarkable) == 20);
static_assert(sizeof(ContentSecurityPolicyHead) == 56);
static_assert(offsetof(ContentSecurityPolicyHead, client) == 8);
static_assert(offsetof(ContentSecurityPolicyHead, protectedURL) == 16);
static_assert(sizeof(ContentSecurityPolicyState) == 120);
static_assert(offsetof(ContentSecurityPolicyState, selfSourceProtocol) == 8);
static_assert(offsetof(ContentSecurityPolicyState, policies) == 16);
static_assert(offsetof(ContentSecurityPolicyState, evalDisabledMessage) == 32);
static_assert(offsetof(ContentSecurityPolicyState, webAssemblyDisabledMessage) == 40);
static_assert(offsetof(ContentSecurityPolicyState, referrer) == 48);
static_assert(offsetof(ContentSecurityPolicyState, sandboxFlags) == 56);
static_assert(offsetof(ContentSecurityPolicyState, isInlineStyleAllowed) == 60);
static_assert(offsetof(ContentSecurityPolicyState, isReportingEnabled) == 61);
static_assert(offsetof(ContentSecurityPolicyState, shouldUpgradeInsecureRequests) == 62);
static_assert(offsetof(ContentSecurityPolicyState, hasAPIPolicy) == 63);
static_assert(offsetof(ContentSecurityPolicyState, httpStatusCode) == 64);
static_assert(offsetof(ContentSecurityPolicyState, scriptHashAlgorithms) == 68);
static_assert(offsetof(ContentSecurityPolicyState, styleHashAlgorithms) == 72);
static_assert(offsetof(ContentSecurityPolicyState, insecureNavigationRequestsToUpgrade) == 80);
static_assert(offsetof(ContentSecurityPolicyState, cachedResponseHeaders) == 88);
static_assert(sizeof(ContentSecurityPolicySdk300) == 176);
static_assert(offsetof(ContentSecurityPolicySdk300, state) == 56);
static_assert(sizeof(ContentSecurityPolicySdk500) == 224);
static_assert(offsetof(ContentSecurityPolicySdk500, documentURL) == 56);
static_assert(offsetof(ContentSecurityPolicySdk500, state) == 104);
static_assert(sizeof(ContentSecurityPolicy) == 232);
static_assert(offsetof(ContentSecurityPolicy, documentURL) == 56);
static_assert(offsetof(ContentSecurityPolicy, state) == 104);
static_assert(offsetof(ContentSecurityPolicy, isHeaderDelivered) == 224);

}  // namespace NKWebKit::WebCoreAbi
