#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ContentSecurityPolicyResponseHeadersAbi.hpp"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyHeader;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyHeaderType;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders;
using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

void Require(bool condition) {
    if (!condition) std::abort();
}

String MakeString(const char* text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text), static_cast<unsigned>(std::strlen(text)));
}

std::string_view View(const String& value) {
    if (!value.impl || !value.impl->length) return {};
    Require((value.impl->hashAndFlags & 4) != 0);
    return {static_cast<const char*>(value.impl->data), value.impl->length};
}

void ReleaseHeaders(ContentSecurityPolicyResponseHeaders& headers) {
    for (unsigned i = 0; i < headers.headers.size; ++i)
        std::destroy_at(headers.headers.buffer + i);
    if (headers.headers.buffer)
        _ZN3WTF8fastFreeEPv(headers.headers.buffer);
    headers.headers = {nullptr, 0, 0};
}

template<typename Function>
bool ThrowsInvalidArgument(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template<typename Constructor>
void CheckConstructor(Constructor construct) {
    alignas(16) unsigned char storage[512]{};
    auto* response = reinterpret_cast<ResourceResponseBase*>(storage);
    _ZN7WebCore16ResourceResponseC1Ev(response);
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(response, 200);

    ContentSecurityPolicyResponseHeaders empty{};
    empty.httpStatusCode = 999;
    empty.emptyForMarkable = true;
    construct(&empty, response);
    Require(empty.headers.buffer == nullptr);
    Require(empty.headers.capacity == 0);
    Require(empty.headers.size == 0);
    Require(empty.httpStatusCode == 200);
    Require(!empty.emptyForMarkable);
    ReleaseHeaders(empty);

    const String blank = MakeString("");
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicy, blank);
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicyReportOnly, blank);
    ContentSecurityPolicyResponseHeaders blankHeaders{};
    construct(&blankHeaders, response);
    Require(blankHeaders.headers.buffer == nullptr);
    Require(blankHeaders.headers.size == 0);
    Require(blankHeaders.httpStatusCode == 200);
    Require(!blankHeaders.emptyForMarkable);
    ReleaseHeaders(blankHeaders);

    const String enforcePolicy = MakeString("default-src 'self'");
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicy, enforcePolicy);
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(response, 404);
    ContentSecurityPolicyResponseHeaders enforceOnly{};
    construct(&enforceOnly, response);
    Require(enforceOnly.headers.buffer != nullptr);
    Require(enforceOnly.headers.size == 1);
    Require(enforceOnly.headers.capacity >= 1);
    Require(enforceOnly.headers.buffer[0].type == ContentSecurityPolicyHeaderType::Enforce);
    Require(View(enforceOnly.headers.buffer[0].value) == "default-src 'self'");
    Require(enforceOnly.httpStatusCode == 404);
    Require(!enforceOnly.emptyForMarkable);
    ReleaseHeaders(enforceOnly);

    const String reportPolicy = MakeString("script-src 'none'");
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicy, blank);
    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicyReportOnly, reportPolicy);
    ContentSecurityPolicyResponseHeaders reportOnly{};
    construct(&reportOnly, response);
    Require(reportOnly.headers.buffer != nullptr);
    Require(reportOnly.headers.size == 1);
    Require(reportOnly.headers.capacity >= 1);
    Require(reportOnly.headers.buffer[0].type == ContentSecurityPolicyHeaderType::Report);
    Require(View(reportOnly.headers.buffer[0].value) == "script-src 'none'");
    Require(reportOnly.httpStatusCode == 404);
    Require(!reportOnly.emptyForMarkable);
    ReleaseHeaders(reportOnly);

    _ZN7WebCore20ResourceResponseBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(response, HTTPHeaderName::ContentSecurityPolicy, enforcePolicy);
    _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(response, 201);
    ContentSecurityPolicyResponseHeaders both{};
    construct(&both, response);
    Require(both.headers.buffer != nullptr);
    Require(both.headers.size == 2);
    Require(both.headers.capacity >= 2);
    Require(both.headers.buffer[0].type == ContentSecurityPolicyHeaderType::Enforce);
    Require(View(both.headers.buffer[0].value) == "default-src 'self'");
    Require(both.headers.buffer[1].type == ContentSecurityPolicyHeaderType::Report);
    Require(View(both.headers.buffer[1].value) == "script-src 'none'");
    Require(both.httpStatusCode == 201);
    Require(!both.emptyForMarkable);
    ReleaseHeaders(both);

    _ZN7WebCore16ResourceResponseD1Ev(response);

    ContentSecurityPolicyResponseHeaders dummy{};
    Require(ThrowsInvalidArgument([&] { construct(nullptr, response); }));
    Require(ThrowsInvalidArgument([&] { construct(&dummy, nullptr); }));
}

}

int main() {
    CheckConstructor(_ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE);
    CheckConstructor(_ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE);
    return 0;
}
