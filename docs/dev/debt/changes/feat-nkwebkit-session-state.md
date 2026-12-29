# libSceNKWebKit

## add Functional

- [Session state encoder](../../../core/libs/prx/libSceNKWebKit/src/SessionHistoryEncoding.cpp) (libSceNKWebKit) - no export calls it yet, and no console module was checked. The bytes follow `encodeLegacySessionState` ([LegacySessionStateCodingNone.cpp L39](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/UIProcess/LegacySessionStateCodingNone.cpp#L39)). The message number in bytes 2 and 3 is counted from the message lists of Sony's sources: 2013 below 6.00, 2206 from 6.00 on. From 9.00 on the list depends on build switches, and 1922 is the number of a PC build. A state object with transferred array buffers cannot be given. Closes when: `WKPageCopySessionState` uses it and its bytes are compared with a console module.
