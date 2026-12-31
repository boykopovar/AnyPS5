#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace NKWebKit::WebCoreAbi {

struct LegacySameSiteInfo {
    bool isSameSite;
    bool isTopSite;
    bool isSafeHTTPMethod;
};

struct LegacyOptionalIdentifier {
    bool engaged;
    std::uint64_t value;
};

struct OptionalIdentifier613 {
    std::uint64_t value;
    bool engaged;
};

struct OptionalFrameIdentifier616 {
    std::uint64_t value;
    std::uint64_t process;
    bool engaged;
};

struct LegacyCookieRequestHeaderFieldValue {
    WtfAbi::String value;
    bool secureCookiesAccessed;
};

struct LegacyCookieRequestHeaderFieldProxy {
    WtfAbi::URL firstParty;
    LegacySameSiteInfo sameSiteInfo;
    WtfAbi::URL url;
    LegacyOptionalIdentifier frameID;
    LegacyOptionalIdentifier pageID;
    bool includeSecureCookies;
};

struct CookieRequestHeaderFieldProxy616 {
    WtfAbi::URL firstParty;
    LegacySameSiteInfo sameSiteInfo;
    WtfAbi::URL url;
    OptionalFrameIdentifier616 frameID;
    OptionalIdentifier613 pageID;
    bool includeSecureCookies;
};

struct LegacyVaryingRequestHeader {
    WtfAbi::String name;
    WtfAbi::String value;
};

struct LegacyCookieJar;

template<typename Frame, typename Page>
using CookieRequestHeaderFieldValueFunction = LegacyCookieRequestHeaderFieldValue (APS5_VABI *)(
    const LegacyCookieJar*, const WtfAbi::URL* firstParty, const LegacySameSiteInfo*, const WtfAbi::URL*, Frame frame, Page page, bool includeSecureCookies);

struct LegacyCookieJarVtable {
    void* cookies;
    void* setCookies;
    void* cookiesEnabled;
    void* cookieRequestHeaderFieldValue;
    void* getRawCookies;
    void* setRawCookie;
    void* deleteCookie;
    void* clearCache;
    void* clearCacheForHost;
    void* completeDestructor;
    void* deletingDestructor;
};

struct StorageSessionProvider {
    struct Vtable {
        void*(APS5_VABI* storageSession)(const StorageSessionProvider*);
        void(APS5_VABI* completeDestructor)(StorageSessionProvider*);
        void(APS5_VABI* deletingDestructor)(StorageSessionProvider*);
    };

    const Vtable* vptr;
    unsigned refCount;
};

struct LegacyCookieJar {
    const LegacyCookieJarVtable* vptr;
    unsigned refCount;
    StorageSessionProvider* storageSessionProvider;
};

static_assert(sizeof(LegacySameSiteInfo) == 3);
static_assert(sizeof(LegacyOptionalIdentifier) == 16);
static_assert(offsetof(LegacyOptionalIdentifier, value) == 8);
static_assert(sizeof(OptionalIdentifier613) == 16);
static_assert(offsetof(OptionalIdentifier613, engaged) == 8);
static_assert(sizeof(OptionalFrameIdentifier616) == 24);
static_assert(offsetof(OptionalFrameIdentifier616, engaged) == 16);
static_assert(sizeof(LegacyCookieRequestHeaderFieldValue) == 16);
static_assert(offsetof(LegacyCookieRequestHeaderFieldValue, secureCookiesAccessed) == 8);
static_assert(!std::is_trivially_copyable_v<LegacyCookieRequestHeaderFieldValue>);
static_assert(sizeof(LegacyCookieRequestHeaderFieldProxy) == 128);
static_assert(offsetof(LegacyCookieRequestHeaderFieldProxy, sameSiteInfo) == 40);
static_assert(offsetof(LegacyCookieRequestHeaderFieldProxy, url) == 48);
static_assert(offsetof(LegacyCookieRequestHeaderFieldProxy, frameID) == 88);
static_assert(offsetof(LegacyCookieRequestHeaderFieldProxy, pageID) == 104);
static_assert(offsetof(LegacyCookieRequestHeaderFieldProxy, includeSecureCookies) == 120);
static_assert(sizeof(CookieRequestHeaderFieldProxy616) == 136);
static_assert(offsetof(CookieRequestHeaderFieldProxy616, sameSiteInfo) == 40);
static_assert(offsetof(CookieRequestHeaderFieldProxy616, url) == 48);
static_assert(offsetof(CookieRequestHeaderFieldProxy616, frameID) == 88);
static_assert(offsetof(CookieRequestHeaderFieldProxy616, pageID) == 112);
static_assert(offsetof(CookieRequestHeaderFieldProxy616, includeSecureCookies) == 128);
static_assert(sizeof(LegacyVaryingRequestHeader) == 16);
static_assert(offsetof(LegacyVaryingRequestHeader, value) == 8);
static_assert(sizeof(LegacyCookieJarVtable) == 88);
static_assert(offsetof(LegacyCookieJarVtable, cookieRequestHeaderFieldValue) == 24);
static_assert(offsetof(LegacyCookieJarVtable, completeDestructor) == 72);
static_assert(sizeof(StorageSessionProvider::Vtable) == 24);
static_assert(offsetof(StorageSessionProvider::Vtable, deletingDestructor) == 16);
static_assert(sizeof(StorageSessionProvider) == 16);
static_assert(offsetof(StorageSessionProvider, refCount) == 8);
static_assert(sizeof(LegacyCookieJar) == 24);
static_assert(offsetof(LegacyCookieJar, vptr) == 0);
static_assert(offsetof(LegacyCookieJar, refCount) == 8);
static_assert(offsetof(LegacyCookieJar, storageSessionProvider) == 16);

}  // namespace NKWebKit::WebCoreAbi
