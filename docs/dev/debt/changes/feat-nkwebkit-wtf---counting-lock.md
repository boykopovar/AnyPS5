# libSceNKWebKit

## add Unknown function info

- [WTF::CountingLock](../../../core/libs/prx/libSceNKWebKit/src/CountingLock.cpp) (libSceNKWebKit) - console ABI and behavior are unverified. The 4-byte `CountingLock` layout (`word` at 0, `IsHeldBit = 1`, `HasParkedBit = 2`, `CountUnit = 4`) and slow paths follow [CountingLock.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/CountingLock.cpp) and its paired `CountingLock.h` / `LockAlgorithm` headers at that revision, using full 32-bit loads in `UnlockSlow` to preserve counts at or above 256. Null pointers and invalid unlocked/handoff states throw instead of crashing. Closes when: compared with a console module.

## remove | `_ZN3WTF12CountingLock10unlockSlowEv` | `y9CL7tutRKQ` |

## remove | `_ZN3WTF12CountingLock8lockSlowEv` | `QSRjO+sqoFU` |
