#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/ResourceResponseStatusAbi.hpp"
#include "prx/libSceNKWebKit/src/FormDataAbi.hpp"
#include "prx/libSceNKWebKit/src/HttpHeaderMapAbi.hpp"
#include "prx/libSceNKWebKit/src/LegacyResourceRequestAbi.hpp"
#include "prx/libSceNKWebKit/src/ResourceRequestAbi.hpp"
#include <cstdint>

extern "C" {

const NKWebKit::WtfAbi::URL& APS5_VABI _ZNK7WebCore19ResourceRequestBase3urlEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase6setURLERKN3WTF3URLE(void* self, const NKWebKit::WtfAbi::URL* url);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase6isNullEv(const void* self);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase7isEmptyEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase17makeUnconditionalEv(void* self);
const NKWebKit::WtfAbi::URL& APS5_VABI _ZNK7WebCore19ResourceRequestBase20firstPartyForCookiesEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase23setFirstPartyForCookiesERKN3WTF3URLE(void* self, const NKWebKit::WtfAbi::URL* url);
const NKWebKit::WtfAbi::String& APS5_VABI _ZNK7WebCore19ResourceRequestBase10httpMethodEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase13setHTTPMethodERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* method);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldENS_14HTTPHeaderNameE(const void* self, NKWebKit::HttpAbi::ProgramHeaderName name);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase18hasHTTPHeaderFieldENS_14HTTPHeaderNameE(const void* self, NKWebKit::HttpAbi::ProgramHeaderName name);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase12httpReferrerEv(const void* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpContentTypeEv(const void* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase13httpUserAgentEv(const void* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase10httpOriginEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, NKWebKit::HttpAbi::ProgramHeaderName name, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPHeaderFieldERKN3WTF6StringES4_(void* self, const NKWebKit::WtfAbi::String* name, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, NKWebKit::HttpAbi::ProgramHeaderName name, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore19ResourceRequestBase18addHTTPHeaderFieldERKN3WTF6StringES4_(void* self, const NKWebKit::WtfAbi::String* name, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore19ResourceRequestBase30addHTTPHeaderFieldIfNotPresentENS_14HTTPHeaderNameERKN3WTF6StringE(void* self, NKWebKit::HttpAbi::ProgramHeaderName name, const NKWebKit::WtfAbi::String* value);
void APS5_VABI _ZN7WebCore19ResourceRequestBase15setHTTPReferrerERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* referrer);
void APS5_VABI _ZN7WebCore19ResourceRequestBase16setHTTPUserAgentERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* userAgent);
void APS5_VABI _ZN7WebCore19ResourceRequestBase18setHTTPContentTypeERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* contentType);
double APS5_VABI _ZNK7WebCore19ResourceRequestBase15timeoutIntervalEv(const void* self);
std::uint8_t APS5_VABI _ZNK7WebCore19ResourceRequestBase11cachePolicyEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase14setCachePolicyENS_26ResourceRequestCachePolicyE(void* self, std::uint8_t cachePolicy);
std::uint8_t APS5_VABI _ZNK7WebCore19ResourceRequestBase8priorityEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase11setPriorityENS_20ResourceLoadPriorityE(void* self, std::uint8_t priority);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase10isSameSiteEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase13setIsSameSiteEb(void* self, bool isSameSite);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase9isTopSiteEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase12setIsTopSiteEb(void* self, bool isTopSite);
double APS5_VABI _ZN7WebCore19ResourceRequestBase22defaultTimeoutIntervalEv();
void APS5_VABI _ZN7WebCore19ResourceRequestBase25setDefaultTimeoutIntervalEd(double timeoutInterval);
void APS5_VABI _ZN7WebCore19ResourceRequestBase20clearHTTPContentTypeEv(void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase15clearHTTPOriginEv(void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase11setHTTPBodyEON3WTF6RefPtrINS_8FormDataENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyResourceRequestBase* self, NKWebKit::WebCoreAbi::FormData** httpBody);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore19ResourceRequestBase15httpHeaderFieldERKN3WTF6StringE(const NKWebKit::WebCoreAbi::LegacyResourceRequestBase* self, const NKWebKit::WtfAbi::String* name);
NKWebKit::WebCoreAbi::LegacyResourceRequestBase APS5_VABI _ZNK7WebCore19ResourceRequestBase17redirectedRequestERKNS_16ResourceResponseEb(
    const NKWebKit::WebCoreAbi::LegacyResourceRequestBase* self, const NKWebKit::WebCoreAbi::ResourceResponseBase* redirectResponse,
    bool shouldClearReferrerOnHTTPSToHTTPRedirect);
void APS5_VABI _ZN7WebCore19ResourceRequestBase12clearPurposeEv(void* self);
NKWebKit::WtfAbi::String APS5_VABI _ZN7WebCore19ResourceRequestBase13partitionNameERKN3WTF6StringE(const NKWebKit::WtfAbi::String* domain);
void APS5_VABI _ZN7WebCore19ResourceRequestBase17clearHTTPReferrerEv(void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase17removeCredentialsEv(void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase17setAsIsolatedCopyERKNS_15ResourceRequestE(void* self, const void* other);
void APS5_VABI _ZN7WebCore19ResourceRequestBase17setCachePartitionERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* cachePartition);
void APS5_VABI _ZN7WebCore19ResourceRequestBase19setHTTPHeaderFieldsENS_13HTTPHeaderMapE(void* self, NKWebKit::WebCoreAbi::HTTPHeaderMap* headerFields);
void APS5_VABI _ZN7WebCore19ResourceRequestBase37setExistingHTTPReferrerToOriginStringEv(void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase50setResponseContentDispositionEncodingFallbackArrayERKN3WTF6StringES4_S4_(void* self, const NKWebKit::WtfAbi::String* first, const NKWebKit::WtfAbi::String* second, const NKWebKit::WtfAbi::String* third);
bool APS5_VABI _ZN7WebCore19ResourceRequestBase5equalERKNS_15ResourceRequestES3_(const void* left, const void* right);
void* APS5_VABI _ZNK7WebCore19ResourceRequestBase12isolatedCopyEv(void* result, const void* self);
const NKWebKit::WebCoreAbi::HTTPHeaderMap& APS5_VABI _ZNK7WebCore19ResourceRequestBase16httpHeaderFieldsEv(const void* self);
void* APS5_VABI _ZNK7WebCore19ResourceRequestBase8httpBodyEv(void* first, const void* second);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase9hasUploadEv(const void* self);
bool APS5_VABI _ZNK7WebCore19ResourceRequestBase13isConditionalEv(const void* self);
void APS5_VABI _ZN7WebCore19ResourceRequestBase22clearHTTPAuthorizationEv(void* self);

}
