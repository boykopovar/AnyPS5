# libSceNKWebKit

## add Functional

- [WebCore text dumps of position constraints](../../../core/libs/prx/libSceNKWebKit/src/ScrollingConstraintsDump.cpp) (libSceNKWebKit) - not compared with a console module. The `operator<<(TextStream&, ...)` overloads for `AbsolutePositionConstraints` and `FixedPositionViewportConstraints` follow [ScrollingConstraints.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/page/scrolling/ScrollingConstraints.cpp#L113-L126) as in 11.x. The 16-byte and 48-byte layouts come from [ScrollingConstraints.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/page/scrolling/ScrollingConstraints.h); titles of 6.00 to 8.xx get the 20 and 56 bytes of [613.1.17](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/scrolling/ScrollingConstraints.h). The `StickyPositionViewportConstraints` overload stays a stub: its text differs between those revisions and 11.x.

## remove | `_ZN7WebCorelsERN3WTF10TextStreamERKNS_27AbsolutePositionConstraintsE` | `3s8eZwwVACU` |

## remove | `_ZN7WebCorelsERN3WTF10TextStreamERKNS_32FixedPositionViewportConstraintsE` | `gkrDbcAYMyA` |
