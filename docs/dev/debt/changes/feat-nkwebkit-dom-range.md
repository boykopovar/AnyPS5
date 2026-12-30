# libSceNKWebKit

## add Functional

- [DOM boundary points and content ranges](../../../core/libs/prx/libSceNKWebKit/src/DomRange.cpp) use WebKit 613 [points](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/BoundaryPoint.cpp#L36-L50), [ranges](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SimpleRange.cpp#L62-L66) and [content endpoints](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/BoundaryPoint.h#L69-L77). The optional point assumes a flag after 16 bytes. A parentless node has no surrounding points. The two points of an attached child can be passed to a SimpleRange constructor. A contents range retains the node twice. Other versions, invalid node access, unwritable counts and cyclic links throw. Closes when: PS5 verifies layout, lifetime and errors and other versions work.

## remove | `_ZN7WebCore30makeRangeSelectingNodeContentsERNS_4NodeE` | `veUz0LV2k1w` |
