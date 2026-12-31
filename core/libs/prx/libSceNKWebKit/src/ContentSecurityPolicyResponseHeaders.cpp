#include "prx/libSceNKWebKit/include/ContentSecurityPolicyResponseHeadersExports.hpp"
#include "prx/libSceNKWebKit/include/NetworkValueExports.hpp"
#include "prx/libSceNKWebKit/include/ResourceResponseExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::HttpAbi::HTTPHeaderName;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyHeader;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyHeaderType;
using NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders;
using NKWebKit::WebCoreAbi::ResourceResponseBase;
using NKWebKit::WtfAbi::String;

bool IsEmpty(const String& value) {
    return !value.impl || !value.impl->length;
}

void ConstructFromResponse(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response) {
    if (!self) throw std::invalid_argument("null WebCore::ContentSecurityPolicyResponseHeaders");
    if (!response) throw std::invalid_argument("null WebCore::ResourceResponse");

    String enforce = _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(response, HTTPHeaderName::ContentSecurityPolicy);
    String report = _ZNK7WebCore20ResourceResponseBase15httpHeaderFieldENS_14HTTPHeaderNameE(response, HTTPHeaderName::ContentSecurityPolicyReportOnly);

    const bool hasEnforce = !IsEmpty(enforce);
    const bool hasReport = !IsEmpty(report);
    const int statusCode = _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(response);
    const std::uint32_t count = static_cast<std::uint32_t>(hasEnforce) + static_cast<std::uint32_t>(hasReport);

    ContentSecurityPolicyHeader* buffer = nullptr;
    if (count) {
        buffer = static_cast<ContentSecurityPolicyHeader*>(_ZN3WTF10fastMallocEm(count * sizeof(ContentSecurityPolicyHeader)));
        std::uint32_t index = 0;
        if (hasEnforce) std::construct_at(buffer + index++, ContentSecurityPolicyHeader{std::move(enforce), ContentSecurityPolicyHeaderType::Enforce});
        if (hasReport) std::construct_at(buffer + index++, ContentSecurityPolicyHeader{std::move(report), ContentSecurityPolicyHeaderType::Report});
    }

    self->headers = {buffer, count, count};
    self->httpStatusCode = statusCode;
    self->emptyForMarkable = false;
}

}

extern "C" {

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response) {
    ConstructFromResponse(self, response);
}

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE(ContentSecurityPolicyResponseHeaders* self, const ResourceResponseBase* response) {
    ConstructFromResponse(self, response);
}

}
