#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseAbi.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

extern "C" {

WTF::Seconds APS5_VABI _ZN7WebCore37computeFreshnessLifetimeForHTTPFamilyERKNS_16ResourceResponseEN3WTF8WallTimeE(
    const NKWebKit::WebCoreAbi::ResourceResponseBase* response, WTF::WallTime responseTime);
void APS5_VABI _ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE(
    WebCore::RedirectChainCacheStatus* chain, const NKWebKit::WebCoreAbi::ResourceResponseBase* response);
void APS5_VABI _ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_(
    NKWebKit::WebCoreAbi::ResourceResponseBase* response, const NKWebKit::WebCoreAbi::ResourceResponseBase* validatingResponse);

}
