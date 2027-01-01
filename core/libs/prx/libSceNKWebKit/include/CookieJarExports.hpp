#pragma once

#include "prx/libSceNKWebKit/src/CookieAbi.hpp"
#include "prx/libSceNKWebKit/src/LegacyCookieJarAbi.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

extern "C" {

NKWebKit::WebCoreAbi::LegacyCookieJar** APS5_VABI _ZN7WebCore9CookieJar6createEON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar** result, NKWebKit::WebCoreAbi::StorageSessionProvider** provider);
void APS5_VABI _ZN7WebCore9CookieJarC1EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, NKWebKit::WebCoreAbi::StorageSessionProvider** provider);
void APS5_VABI _ZN7WebCore9CookieJarC2EON3WTF3RefINS_22StorageSessionProviderENS1_13DumbPtrTraitsIS3_EEEE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, NKWebKit::WebCoreAbi::StorageSessionProvider** provider);
void APS5_VABI _ZN7WebCore9CookieJarD1Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self);
void APS5_VABI _ZN7WebCore9CookieJarD2Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self);
void APS5_VABI _ZN7WebCore9CookieJarD0Ev(NKWebKit::WebCoreAbi::LegacyCookieJar* self);
bool APS5_VABI _ZNK7WebCore9CookieJar14cookiesEnabledERKNS_8DocumentE(const NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void* document);
NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore9CookieJar29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesE(const NKWebKit::WebCoreAbi::LegacyCookieJar* self, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool includeSecureCookies);
void APS5_VABI _ZN7WebCore9CookieJar12setRawCookieERKNS_8DocumentERKNS_6CookieE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void* document, const NKWebKit::WebCoreAbi::Cookie* cookie);
void APS5_VABI _ZN7WebCore9CookieJar12deleteCookieERKNS_8DocumentERKN3WTF3URLERKNS4_6StringE(NKWebKit::WebCoreAbi::LegacyCookieJar* self, const void* document, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* name);

}
