# libSceJsc

## add Functional

- [WTF::RunLoop main-thread identity, wakeUp, iterate, and TimerBase::~TimerBase](../../../core/libs/prx/libSceJsc/src/RunLoop.cpp) (libSceJsc) - console WebKit version and `RunLoop` layout are unverified; follows pinned [RunLoop.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/RunLoop.h), [RunLoop.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/RunLoop.cpp) and [RunLoopGeneric.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/generic/RunLoopGeneric.cpp). `wakeUp` updates registered thread-local state without allocating entries for unowned guest pointers; `TimerBase::~TimerBase` (`D0`) clears fields and frees via `_ZdlPv_nid_postfix`. Null `this` throws. Closes when: compared with a console module.

## remove | `_ZN3WTF7RunLoop6isMainEv` | `4znIAFaCTDE` |

## remove | `_ZN3WTF7RunLoop7iterateEv` | `2TTHEYSAN-M` |
