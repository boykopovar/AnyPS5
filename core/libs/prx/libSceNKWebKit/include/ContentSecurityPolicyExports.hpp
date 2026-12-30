#pragma once

#include "prx/libSceNKWebKit/src/ContentSecurityPolicyAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceRequestAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseAbi.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

extern "C" {

void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientC2Ev(NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* self);
void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientC2ERKS0_(NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* self, const NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* other);
void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientD1Ev(NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* self);
void APS5_VABI _ZN7WebCore27ContentSecurityPolicyClientD0Ev(NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* self);

void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC1ERKNS_16ResourceResponseE(NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders* self, const NKWebKit::WebCoreAbi::ResourceResponseBase* response);
void APS5_VABI _ZN7WebCore36ContentSecurityPolicyResponseHeadersC2ERKNS_16ResourceResponseE(NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders* self, const NKWebKit::WebCoreAbi::ResourceResponseBase* response);

void APS5_VABI _ZN7WebCore21ContentSecurityPolicyC1EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(void* self, NKWebKit::WtfAbi::URL* protectedURL, NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* client);
void APS5_VABI _ZN7WebCore21ContentSecurityPolicyC2EON3WTF3URLEPNS_27ContentSecurityPolicyClientE(void* self, NKWebKit::WtfAbi::URL* protectedURL, NKWebKit::WebCoreAbi::ContentSecurityPolicyClient* client);
void APS5_VABI _ZN7WebCore21ContentSecurityPolicyD1Ev(void* self);
void APS5_VABI _ZN7WebCore21ContentSecurityPolicyD2Ev(void* self);
void APS5_VABI _ZN7WebCore21ContentSecurityPolicy17didReceiveHeadersERKNS_36ContentSecurityPolicyResponseHeadersEON3WTF6StringENS0_19ReportParsingErrorsE(void* self, const NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders* headers, NKWebKit::WtfAbi::String* referrer, int reportParsingErrors);
NKWebKit::WebCoreAbi::ContentSecurityPolicyResponseHeaders APS5_VABI _ZNK7WebCore21ContentSecurityPolicy15responseHeadersEv(void* self);
bool APS5_VABI _ZNK7WebCore21ContentSecurityPolicy22overridesXFrameOptionsEv(void* self);
void APS5_VABI _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERN3WTF3URLENS0_19InsecureRequestTypeE(void* self, NKWebKit::WtfAbi::URL* url, int requestType);
void APS5_VABI _ZNK7WebCore21ContentSecurityPolicy30upgradeInsecureRequestIfNeededERNS_15ResourceRequestENS0_19InsecureRequestTypeE(void* self, NKWebKit::WebCoreAbi::ResourceRequestBase* request, int requestType);

}
