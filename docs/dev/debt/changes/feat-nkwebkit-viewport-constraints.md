# libSceNKWebKit

## add Functional

- [Fixed and sticky viewport constraint layer positions](../../../core/libs/prx/libSceNKWebKit/src/ScrollingConstraints.cpp) (libSceNKWebKit) - not compared with a console module. `FixedPositionViewportConstraints::layerPositionForViewportRect` and `StickyPositionViewportConstraints::layerPositionForConstrainingRect` follow [ScrollingConstraints.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/scrolling/ScrollingConstraints.cpp#L39-L107) on the 48- and 104-byte layouts of [ScrollingConstraints.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/page/scrolling/ScrollingConstraints.h), and for titles of 6.00 to 8.xx on the 56 and 120 bytes of [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/scrolling/ScrollingConstraints.h). A null object or rect throws. Closes when: compared with a console module.

## remove | `_ZNK7WebCore32FixedPositionViewportConstraints28layerPositionForViewportRectERKNS_9FloatRectE` | `BEErbU1FwoI` |

## remove | `_ZNK7WebCore33StickyPositionViewportConstraints32layerPositionForConstrainingRectERKNS_9FloatRectE` | `RjbmUrQcU28` |
