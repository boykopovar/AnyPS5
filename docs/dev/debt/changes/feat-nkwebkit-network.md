# libSceNKWebKit

## add Unknown function info

- [Network value layouts per program](../../../core/libs/prx/libSceNKWebKit/src/NetworkValueAbi.hpp) (libSceNKWebKit) - not compared with a console module. A response has 256 bytes in WebKit 610.2.2, 272 in 613.1.17 and 280 in 616.1.27, an error 88, 80 and 80, `AuthenticationChallengeBase` 448, 464 and 472. The constructors get raw memory, so the program's version decides. A program for 4.00 to 5.50 gets a fourth layout from Sony's packages for 4.00 and 5.00, where `CertificateInfo` has a private key and a password, `Credential` a certificate and `ResourceError` two more flags: a response of 280 bytes, a challenge of 560. Versions between two packages get the layout of the older one, and those below 3.00 the one of 3.00, though Sony published WebKit 608.1.48 for them. A name that only the 3.20 module exports follows the version too if the 613.1.17 source still exports it. Closes when: compared with console modules of all versions.
- [WebCore::ResourceResponse, ResourceError, CertificateInfo and AuthenticationChallenge values](../../../core/libs/prx/libSceNKWebKit/src/NetworkValueAbi.hpp) (libSceNKWebKit) - not compared with a console module. They follow [ResourceResponseBase.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceResponseBase.cpp), [ResourceErrorBase.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceErrorBase.cpp) and Sony's changed curl files. The unset bits of `m_initLevel` are zero. Certificate error texts come from libSceLibreSsl, which has no name for the codes 1 and 62 to 69. Metrics are only released, never created. Faults: null arguments and an invalid vector size. Closes when: compared with a console module.
- [Places in AuthenticationChallengeBase](../../../core/libs/prx/libSceNKWebKit/src/AuthenticationChallengeBase.cpp) (libSceNKWebKit) - measured on one module only, the one that this repository calls 11.00: response at 0x70, error at 0x180. That fits the 272 bytes of a response in WebKit 613.1.17, which programs for 6.00 to 8.60 have. In 616.1.27 a response has 280 bytes and the error is at 0x188; programs from 9.00 on get that place. Closes when: measured on a module of 9.00 or later.
- [WebCore::NetworkStorageSession state](../../../core/libs/prx/libSceNKWebKit/src/NetworkStorageSession.cpp) (libSceNKWebKit) - not compared with a console module. Construction, destruction, storage access, blocked and app-bound domains and age caps follow [NetworkStorageSession.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/NetworkStorageSession.cpp); a session has 160 bytes in WebKit 610.2.2, 176 in 613.1.17 and 200 in 616.1.27. For 6.00 to 8.60 `maxAgeCacheCap` returns in registers, as with libc++. Names that only the 3.20 module exports follow the [2020 file](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/network/NetworkStorageSession.cpp). `hasCookies` and `setAllCookiesToSameSiteStrict` answer without looking at the cookies, as in the curl file. Its database pointer is not a `CookieJarDB`. Closes when: compared with console modules of all versions.
- [WebCore::NetworkStorageSession cookies for a page](../../../core/libs/prx/libSceNKWebKit/src/SessionCookieJar.cpp) (libSceNKWebKit) - not compared with a console module. `setCookie`, `getAllCookies`, `cookiesForDOM`, the request header values, `getRawCookies` and the deletions follow [CookieJarDB.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/CookieJarDB.cpp). The cookies stay in memory: the original keeps those of a session that is not ephemeral in `cookie.jar.db`, shared by all such sessions. The first party, the same-site data, the frame, the page and tracking prevention are ignored there and here. The order of cookies with equally long paths is the order of storing. `setCookiesFromDOM` still throws, because its cookie parser is missing. Closes when: the store is written to the save data of the program.
- [WebCore::NetworkStorageSession::deleteCookie(const Cookie&)](../../../core/libs/prx/libSceNKWebKit/src/SessionCookies.cpp) (libSceNKWebKit) - not compared with a console module. The jar removes the cookies whose name, path and domain (in any letter case) equal those of the argument. [NetworkStorageSessionCurl.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/curl/NetworkStorageSessionCurl.cpp) builds an address from the domain and the path and removes what fits the parsed address, so a cookie without a path removes the stored one with the path `/`; here it removes only one stored without a path. Closes when: the jar reads the address too.
- [WebCore::CookieJar](../../../core/libs/prx/libSceNKWebKit/src/CookieJar.cpp) (libSceNKWebKit) - not compared with a console module. Creation, destruction, `cookiesEnabled`, `setRawCookie`, `deleteCookie` and the header value for a URL follow [CookieJar.cpp](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/loader/CookieJar.cpp). The virtual table has the 2020 order. Its entries for `cookies`, `setCookies`, `getRawCookies` and the header value for a document stop by name, because they read a document, its frame and its page. Closes when: these four functions exist.
- [WebCore::CredentialStorage::clearCredentials](../../../core/libs/prx/libSceNKWebKit/src/CredentialStorage.cpp) (libSceNKWebKit) - not compared with a console module. It releases the three tables of [CredentialStorage.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CredentialStorage.h) in the layout of the program's version. `originsWithSessionCredentials` returns an empty list, as in every build without Apple's credential storage. No finished function fills the tables. Closes when: compared with a console module.

## change [WebCore::ResourceResponseBase]

- [WebCore::ResourceResponseBase](../../../core/libs/prx/libSceNKWebKit/src/ResourceResponse.cpp) - guest layout and header ordinals are unverified on console. [Historical WebKit](https://github.com/WebKit/WebKit/blob/e12a212a531a/Source/WebCore/platform/network/ResourceResponseBase.h) and the [PlayStation source](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/ResourceResponseBase.h) agree through the 32-byte header map at offset 80. These exports assume curl's no-op lazy initialization. Cache and date getters parse live headers without writing fields beyond the known prefix. Below 9.00 a file name keeps the bytes of the header as Latin-1 and Unicode white space is cut, as in 610.2.2 and 613.1.17. Status, flags, certificate data and the constructors stand under the network values.

## change [WebCore::CredentialBase]

- [WebCore::CredentialBase](../../../core/libs/prx/libSceNKWebKit/src/CredentialBase.cpp) (libSceNKWebKit) - the 24-byte layout in `CredentialBaseAbi.hpp` follows [CredentialBase.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/CredentialBase.h) and assumes the generic [Credential.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/Credential.h) (no Cocoa or Soup fields); it is unverified against the PS5 module. For a program built for 4.00 to 5.50, `compare` also looks at the certificate of its 88-byte credentials, as in `WebKit-400.zip` of [Sony's source page](https://www.playstation.com/en-us/oss/ps5/webkit/). The 10 exports follow [CredentialBase.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/CredentialBase.cpp).

## remove `_ZN7WebCore20ResourceResponseBaseC1Ev`

## remove `_ZN7WebCore20ResourceResponseBaseC2Ev`

## remove `_ZN7WebCore20ResourceResponseBaseC1ERKN3WTF3URLERKNS1_6StringExS7_`

## remove `_ZN7WebCore20ResourceResponseBaseC2ERKN3WTF3URLERKNS1_6StringExS7_`

## remove `_ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_`

## remove `_ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE`

## remove `_ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx`

## remove `_ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi`

## remove `_ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE`

## remove `_ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv`

## remove `_ZNK7WebCore20ResourceResponseBase12isSuccessfulEv`

## remove `_ZNK7WebCore20ResourceResponseBase13isRedirectionEv`

## remove `_ZNK7WebCore20ResourceResponseBase6sourceEv`

## remove `_ZNK7WebCore17ResourceErrorBase12isolatedCopyEv`

## remove `_ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE`

## remove `_ZN7WebCore23SynchronousLoaderClient24platformBadResponseErrorEv`

## remove `_ZNK7WebCore15CertificateInfo12isolatedCopyEv`

## remove `_ZN7WebCore27AuthenticationChallengeBaseC1Ev`

## remove `_ZN7WebCore27AuthenticationChallengeBaseC2Ev`

## remove `_ZN7WebCore21NetworkStorageSessionD1Ev`

## remove `_ZN7WebCore21NetworkStorageSessionD2Ev`

## remove `_ZNK7WebCore21NetworkStorageSession28shouldBlockThirdPartyCookiesERKNS_17RegistrableDomainE`

## remove `_ZNK7WebCore21NetworkStorageSession55shouldBlockThirdPartyCookiesButKeepFirstPartyCookiesForERKNS_17RegistrableDomainE`

## remove `_ZNK7WebCore21NetworkStorageSession33hasHadUserInteractionAsFirstPartyERKNS_17RegistrableDomainE`

## remove `_ZN7WebCore21NetworkStorageSession38setCacheMaxAgeCapForPrevalentResourcesEN3WTF7SecondsE`

## remove `_ZN7WebCore21NetworkStorageSession40resetCacheMaxAgeCapForPrevalentResourcesEv`

## remove `_ZN7WebCore21NetworkStorageSession45setPrevalentDomainsToBlockAndDeleteCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE`

## remove `_ZN7WebCore21NetworkStorageSession43setPrevalentDomainsToBlockButKeepCookiesForERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE`

## remove `_ZN7WebCore21NetworkStorageSession41setDomainsWithUserInteractionAsFirstPartyERKN3WTF6VectorINS_17RegistrableDomainELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE`

## remove `_ZN7WebCore21NetworkStorageSession22removeAllStorageAccessEv`

## remove `_ZNK7WebCore21NetworkStorageSession26getAllStorageAccessEntriesEv`

## remove `_ZN7WebCore21NetworkStorageSession47resetCrossSiteLoadsWithLinkDecorationForTestingEv`

## remove `_ZN7WebCore21NetworkStorageSession31setThirdPartyCookieBlockingModeENS_28ThirdPartyCookieBlockingModeE`

## remove `_ZN7WebCore21NetworkStorageSession29setAllCookiesToSameSiteStrictERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvvEEE`

## remove `_ZNK7WebCore21NetworkStorageSession10hasCookiesERKNS_17RegistrableDomainEON3WTF17CompletionHandlerIFvbEEE`

## remove `_ZN7WebCore9CookieJarD1Ev`

## remove `_ZN7WebCore9CookieJarD2Ev`

## remove `_ZN7WebCore9CookieJarD0Ev`

## remove `_ZNK7WebCore9CookieJar14cookiesEnabledERKNS_8DocumentE`

## remove `_ZN7WebCore9CookieJar12setRawCookieERKNS_8DocumentERKNS_6CookieE`

## remove `_ZN7WebCore17CredentialStorage16clearCredentialsEv`

## remove `_ZN7WebCore21NetworkStorageSession9setCookieERKNS_6CookieE`

## remove `_ZN7WebCore21NetworkStorageSession13getAllCookiesEv`

## remove `_ZN7WebCore21NetworkStorageSession17domCookiesForHostERKN3WTF6StringE`

## remove `_ZNK7WebCore21NetworkStorageSession18cookieAcceptPolicyEv`
