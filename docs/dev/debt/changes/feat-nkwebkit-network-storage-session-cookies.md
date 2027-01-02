# libSceNKWebKit

## add Functional

- [WebCore::NetworkStorageSession cookie storage](../../../core/libs/prx/libSceNKWebKit/src/SessionCookies.cpp) (libSceNKWebKit) - `getCookies` and `setCookies` use a host-memory jar by URL, as in [Soup](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/soup/NetworkStorageSessionSoup.cpp). The PlayStation build uses [Curl](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/curl/NetworkStorageSessionCurl.cpp), where the first always returns an empty list and the second ignores the URL. This jar checks the origin domain and secure scheme, and omits `commentURL` until URL ownership is modeled. Constructing or destroying a session drops its jar. Below 6.00 `Cookie::expires` has its flag before the value. Public suffixes, acceptance policy, partitioning and non-ASCII case folding are unverified. Closes when: compared with a console module.

## remove `_ZN7WebCore21NetworkStorageSession10getCookiesERKN3WTF3URLE`

## remove `_ZN7WebCore21NetworkStorageSession10setCookiesERKN3WTF6VectorINS_6CookieELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEERKNS1_3URLESB_`
