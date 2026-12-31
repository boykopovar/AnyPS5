# libSceNKWebKit

## add Functional

- [JSC::FreeList::dump](../../../core/libs/prx/libSceNKWebKit/src/JscDumps.cpp) (libSceNKWebKit) - not compared with a console module. Follows `PS5-WebKit-11.x@80f77e94c63ee7202eec3d4b5b1a021dd89011ba` `FreeList.h`/`FreeList.cpp` (40-byte 11.x layout: `intervalStart` 0, `intervalEnd` 8, `nextInterval` 16, `secret` 24, `originalSize` 32, `cellSize` 36; not the older 3.20 `libSceJsc` layout) and formats `"{nextInterval = %p, secret = %" PRIu64 ", intervalStart = %p, intervalEnd = %p, originalSize = %u}"` via `WTF::PrintStream` with checked guest reads. Null `self`/`out` throw `std::invalid_argument`; unreadable guest memory or vtable slots stop via `NotImplementedAt_nid_no_patch`. Closes when: compared with a console module.

## remove | `_ZNK3JSC8FreeList4dumpERN3WTF11PrintStreamE` | `w-pn1iTYQo0` |
