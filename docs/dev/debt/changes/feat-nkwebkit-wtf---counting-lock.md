# libSceNKWebKit

## add Unknown function info

- [WTF::CountingLock](../../../core/libs/prx/libSceNKWebKit/src/CountingLock.cpp) (libSceNKWebKit) - console ABI and behavior are unverified. The 4-byte `CountingLock` layout (`m_word` at offset 0, `isHeldBit = 1`, `hasParkedBit = 2`, `countUnit = 4`) and slow paths follow [CountingLock.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/CountingLock.h), [CountingLock.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/CountingLock.cpp), [LockAlgorithm.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/LockAlgorithm.h) and [LockAlgorithmInlines.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/LockAlgorithmInlines.h), using full 32-bit `Word` loads in `UnlockSlow` so counts at or above 256 are preserved instead of truncated. Null pointers and invalid unlocked states throw instead of crashing. Closes when: compared with a console module.

## remove | `_ZN3WTF12CountingLock10unlockSlowEv` | `y9CL7tutRKQ` |

## remove | `_ZN3WTF12CountingLock8lockSlowEv` | `QSRjO+sqoFU` |
