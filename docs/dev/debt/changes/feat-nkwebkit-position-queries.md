# libSceNKWebKit

## add Functional

- [WebCore::Position node queries](../../../core/libs/prx/libSceNKWebKit/src/PositionQueries.cpp) (libSceNKWebKit) - 613 layout only. The [anchor, offset and flags](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Position.h#L211-L217) at bytes 0, 8 and 12 match [#24350](https://github.com/boykopovar/AnyPS5/pull/24350). The [container](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Position.cpp#L166-L182) and [neighbors](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/Position.cpp#L278-L318) return null for unknown anchors. Other layouts and unreadable inputs throw. The caller keeps the anchor alive. Borrowed results are unprobed. Closes when: console verifies neighbors and faults on all layouts.

## remove | `_ZNK7WebCore8Position13containerNodeEv` | `-d0d1BTY40s` |

## remove | `_ZNK7WebCore8Position24computeNodeAfterPositionEv` | `81cc-11uj3k` |

## remove | `_ZNK7WebCore8Position25computeNodeBeforePositionEv` | `vqTAC3fu1io` |
