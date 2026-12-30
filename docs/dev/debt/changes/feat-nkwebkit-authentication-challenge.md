# libSceNKWebKit

## add Unknown function info

- [AuthenticationChallenge getters and platformCompare](../../../core/libs/prx/libSceNKWebKit/src/AuthenticationChallengeBase.cpp) - not compared with a console module. isNull and nullify use the m_isNull byte at 0. platformCompare follows [AuthenticationChallengeCurl.cpp:141–144](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/network/curl/AuthenticationChallengeCurl.cpp#L141-L144): isForMainResource, isInMainFrame and requestURL, after the base of the program's version and, below 9.00, the client; requestURL compares as WTF::URL operator== (WTF::equal(StringImpl*, StringImpl*)). authenticationClient gives the stored client below 9.00 and null from 9.00 on, whose class has none; nulls throw where the console dereferences, except in authenticationClient, which gives null. Closes when: compared with a console module.

- [AuthenticationChallenge construction with a protection space](../../../core/libs/prx/libSceNKWebKit/src/AuthenticationChallengeBase.cpp) (libSceNKWebKit) - stays throwing, as does compare. The other constructors, copies, assignment and destruction are described under the network values. Closes when: implemented.

## remove | `_ZN7WebCore27AuthenticationChallengeBase7nullifyEv` | `FGotBpRW4fs` |

## remove | `_ZNK7WebCore27AuthenticationChallengeBase6isNullEv` | `mxh32RfHg5Y` |
