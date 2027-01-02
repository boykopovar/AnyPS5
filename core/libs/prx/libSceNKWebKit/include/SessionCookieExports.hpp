#pragma once

#include "prx/libSceNKWebKit/src/CookieAbi.hpp"
#include "prx/libSceNKWebKit/src/LegacyCookieJarAbi.hpp"

#include <cstdint>

extern "C" {

NKWebKit::WebCoreAbi::CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE(const void* session, const NKWebKit::WtfAbi::URL* url);

void APS5_VABI _ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_(const void* session, const NKWebKit::WebCoreAbi::CookieVector* cookies, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::URL* firstParty);

void APS5_VABI _ZN7WebCore21NetworkStorageSession12deleteCookieERKNS_6CookieE(const void* session, const NKWebKit::WebCoreAbi::Cookie* cookie);

void APS5_VABI _ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE(const void* session, const NKWebKit::WebCoreAbi::Cookie* cookie);

NKWebKit::WebCoreAbi::CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession13getAllCookiesEv(const void* session);

NKWebKit::WebCoreAbi::CookieVector APS5_VABI _ZN7WebCore21NetworkStorageSession17domCookiesForHostERKN3WTF6StringE(const void* session, const NKWebKit::WtfAbi::String* host);

void APS5_VABI _ZN7WebCore21NetworkStorageSession16deleteAllCookiesEv(const void* session);

void APS5_VABI _ZNK7WebCore21NetworkStorageSession12deleteCookieERKN3WTF3URLERKNS1_6StringE(const void* session, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* name);

std::uint8_t APS5_VABI _ZNK7WebCore21NetworkStorageSession18cookieAcceptPolicyEv(const void* session);

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession13cookiesForDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool includeSecureCookies, bool shouldAskITP, bool relaxThirdPartyCookieBlocking);

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_20IncludeSecureCookiesENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool includeSecureCookies, bool shouldAskITP, bool relaxThirdPartyCookieBlocking);

NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldValue APS5_VABI _ZNK7WebCore21NetworkStorageSession29cookieRequestHeaderFieldValueERKNS_29CookieRequestHeaderFieldProxyE(const void* session, const NKWebKit::WebCoreAbi::LegacyCookieRequestHeaderFieldProxy* proxy);

bool APS5_VABI _ZNK7WebCore21NetworkStorageSession13getRawCookiesERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPENS_35ShouldRelaxThirdPartyCookieBlockingERNS1_6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(const void* session, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, bool shouldAskITP, bool relaxThirdPartyCookieBlocking, NKWebKit::WebCoreAbi::CookieVector* rawCookies);

void APS5_VABI _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(const void* session, const NKWebKit::WtfAbi::StringVector* hostnames);

void APS5_VABI _ZN7WebCore21NetworkStorageSession25deleteCookiesForHostnamesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEENS_22IncludeHttpOnlyCookiesE(const void* session, const NKWebKit::WtfAbi::StringVector* hostnames, std::uint8_t includeHttpOnlyCookies);

void APS5_VABI _ZN7WebCore21NetworkStorageSession23getHostnamesWithCookiesERN3WTF7HashSetINS1_6StringENS1_11DefaultHashIS3_EENS1_10HashTraitsIS3_EEEE(const void* session, void* hostnames);

void APS5_VABI _ZNK7WebCore21NetworkStorageSession17setCookiesFromDOMERKN3WTF3URLERKNS_12SameSiteInfoES4_NS1_8OptionalINS1_16ObjectIdentifierINS_19FrameIdentifierTypeEEEEENS8_INS9_INS_18PageIdentifierTypeEEEEENS_12ShouldAskITPERKNS1_6StringENS_35ShouldRelaxThirdPartyCookieBlockingE(const void* session, const NKWebKit::WtfAbi::URL* firstParty, const NKWebKit::WebCoreAbi::LegacySameSiteInfo* sameSiteInfo, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* frame, const NKWebKit::WebCoreAbi::LegacyOptionalIdentifier* page, std::uint8_t shouldAskITP, const NKWebKit::WtfAbi::String* value, std::uint8_t shouldRelaxThirdPartyCookieBlocking);

}
