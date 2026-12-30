# libSceNKWebKit

## add Functional

- [WebCore cache rules](../../../core/libs/prx/libSceNKWebKit/src/CacheValidation.cpp) (libSceNKWebKit) - `computeFreshnessLifetimeForHTTPFamily`, `updateRedirectChainStatus` and `updateResponseHeadersAfterRevalidation` are compared with builds of WebKit 610 with the changes of 3.00, 4.00 and 5.00, 613.1.17 and 616, not with a console module. They follow [CacheValidation.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CacheValidation.cpp). From 9.00 on, headers that start with `content-security-` are updated as well. The headers are parsed on each call, and the marks inside the response that say so stay unset, as with the getters of `ResourceResponseBase`. Nothing in this library calls them, since it has no HTTP cache. Closes when: compared with a console module.
- [WebCore::LoggedInStatus](../../../core/libs/prx/libSceNKWebKit/src/LoggedInStatus.cpp) (libSceNKWebKit) - compared with the same builds of WebKit, not with a console module. `create` in [LoggedInStatus.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/LoggedInStatus.cpp) copies its object into a second one and never frees the first; this one makes a single object, so the counts of the two texts are one reference lower than there. Nothing in this library keeps or asks for the status of a site. Closes when: compared with a console module.

## remove `_ZN7WebCore14LoggedInStatus13setTimeToLiveEN3WTF7SecondsE`

## remove `_ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeE`

## remove `_ZN7WebCore14LoggedInStatus6createERKNS_17RegistrableDomainERKN3WTF6StringENS0_19CredentialTokenTypeENS0_18AuthenticationTypeENS4_7SecondsE`

## remove `_ZN7WebCore25updateRedirectChainStatusERNS_24RedirectChainCacheStatusERKNS_16ResourceResponseE`

## remove `_ZN7WebCore37computeFreshnessLifetimeForHTTPFamilyERKNS_16ResourceResponseEN3WTF8WallTimeE`

## remove `_ZN7WebCore38updateResponseHeadersAfterRevalidationERNS_16ResourceResponseERKS0_`

## remove `_ZNK7WebCore14LoggedInStatus10hasExpiredEv`

## remove `_ZNK7WebCore14LoggedInStatus6expiryEv`
