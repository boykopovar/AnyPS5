#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/ContentSecurityPolicyResponseHeadersAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseAbi.hpp"

extern "C" {

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE(NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders* self, const NKWebKit::WebCoreAbi::ResourceResponseBase* response);
void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE(NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders* self, const NKWebKit::WebCoreAbi::ResourceResponseBase* response);

}
