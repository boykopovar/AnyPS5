# libSceJsc

## add Functional

- [WTF::RunLoop main-thread identity, wakeUp, iterate, and TimerBase::~TimerBase](../../../core/libs/prx/libSceJsc/src/RunLoop.cpp) (libSceJsc) - not compared with a console module; the console WebKit version is unverified. Derived from pinned [RunLoop.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/RunLoop.h), [RunLoop.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/RunLoop.cpp), and [RunLoopGeneric.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/generic/RunLoopGeneric.cpp). `initializeMain` records the calling thread once and `isMain` checks current-thread identity; `wakeUp` and `iterate` track per-`RunLoop` wakeup state via a host-side registry so guest `RunLoop` instances are never dereferenced for `Lock`/`Condition` fields; `TimerBase::~TimerBase` (`D0`) clears `runLoop` and `scheduledTask` on the 24-byte `TimerBase` layout and deletes the object. Closes when: compared with a console module.

## remove | `_ZN3WTF7RunLoop6isMainEv` | `4znIAFaCTDE` |

## remove | `_ZN3WTF7RunLoop7iterateEv` | `2TTHEYSAN-M` |
