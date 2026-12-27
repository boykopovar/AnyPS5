# libSceNKWebKit

## add Unknown function info

- [Network value layouts per program](../../../core/libs/prx/libSceNKWebKit/src/NetworkValueAbi.hpp) (libSceNKWebKit) - not compared with a console module. A response has 256 bytes in WebKit 610.2.2, 272 in 613.1.17 and 280 in 616.1.27, an error 88, 80 and 80, `AuthenticationChallengeBase` 448, 464 and 472. The constructors get raw memory, so the program's version decides. A program for 4.00 to 5.50 gets a fourth layout from Sony's packages for 4.00 and 5.00, where `CertificateInfo` has a private key and a password, `Credential` a certificate and `ResourceError` two more flags: a response of 280 bytes, a challenge of 560. Versions between two packages get the layout of the older one, and those below 3.00 the one of 3.00, though Sony published WebKit 608.1.48 for them. A name that only the 3.20 module exports follows the version too if the 613.1.17 source still exports it. Closes when: compared with console modules of all versions.
- [WebCore::ResourceResponse, ResourceError, CertificateInfo and AuthenticationChallenge values](../../../core/libs/prx/libSceNKWebKit/src/NetworkValueAbi.hpp) (libSceNKWebKit) - not compared with a console module. They follow [ResourceResponseBase.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceResponseBase.cpp), [ResourceErrorBase.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ResourceErrorBase.cpp) and Sony's changed curl files. The unset bits of `m_initLevel` are zero. Certificate error texts come from libSceLibreSsl, which has no name for the codes 1 and 62 to 69. Metrics are only released, never created. Faults: null arguments and an invalid vector size. Closes when: compared with a console module.
- [Places in AuthenticationChallengeBase](../../../core/libs/prx/libSceNKWebKit/src/AuthenticationChallengeBase.cpp) (libSceNKWebKit) - measured on one module only, the one that this repository calls 11.00: response at 0x70, error at 0x180. That fits the 272 bytes of a response in WebKit 613.1.17, which programs for 6.00 to 8.60 have. In 616.1.27 a response has 280 bytes and the error is at 0x188; programs from 9.00 on get that place. Closes when: measured on a module of 9.00 or later.
- [WebCore::internalError and the errors of EmptyFrameLoaderClient](../../../core/libs/prx/libSceNKWebKit/src/InternalError.cpp) (libSceNKWebKit) - return 80 bytes to every program. Below 6.00 an error has 88: the TLS error flags at 80 and, from 4.00 on, two flags at 84 stay unwritten, and `isolatedCopy` copies them. Closes when: the errors have the layout of the program's version.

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
