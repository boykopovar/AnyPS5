# libSceNKWebKit

## add Functional

- [WebCore::PlatformTimeRanges::dump](../../../core/libs/prx/libSceNKWebKit/src/Media.cpp) (libSceNKWebKit) - not compared with a console module: follows pinned PS5 11.x `PlatformTimeRanges.cpp:328-335`, returning early on empty ranges and otherwise printing `[`, `start`, `..`, `end`, `] ` via `AtomicPrint` and `MediaTime::dump` after validating guest `m_ranges` and `PrintStream` vtable slots. Closes when: compared with a console module.

## remove | `_ZNK7WebCore18PlatformTimeRanges4dumpERN3WTF11PrintStreamE` | `PeTaOgXASCo` |
