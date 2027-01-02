# libSceNKWebKit

## add Functional

- [Pattern transform and FloatRect::fitToPoints](../../../core/libs/prx/libSceNKWebKit/src/Pattern.cpp) - not compared with a console module. `Pattern::setPatternSpaceTransform` and [`FloatRect::fitToPoints`](../../../core/libs/prx/libSceNKWebKit/src/FloatRectFit.cpp) are in the 3.20 list only; 613.1.17 [Pattern.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Pattern.h) and [FloatRect.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/FloatRect.cpp) are alike. The transform has the same place in 610 and 613; `fitToPoints` writes the `FloatRect` form of the title's version. The `Pattern` constructor, `create` and destructors stay stubs, as 613 holds a `NativeImage` where 3.20 has an `Image`, and so do all gradient functions, as 613 gradients carry a colour interpolation method. Closes when: the stubs are written and all compared with a console module.
- [Paths](../../../core/libs/prx/libSceNKWebKit/src/Path.cpp) (libSceNKWebKit) - all 20 functions stop by name for titles below 6.00 and from 9.00: 610.2.2 keeps the flag of the element list in front of it, and the 616.1.27 `Path` has 64 bytes. Not compared with a console module. For 6.00 to 8.60 they follow 613.1.17 [Path.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Path.cpp) and [PathCairo.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/cairo/PathCairo.cpp): a cairo context, then an optional list of elements. A call checks its objects and arguments once; what they point to is read directly. Closes when: the forms below 6.00 and from 9.00 are written and all are compared with a console module.

## remove `_ZN7WebCore4Path12closeSubpathEv`

## remove `_ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_`

## remove `_ZN7WebCore4Path6moveToERKNS_10FloatPointE`

## remove `_ZN7WebCore4Path9addLineToERKNS_10FloatPointE`

## remove `_ZN7WebCore4PathC1ERKS0_`

## remove `_ZN7WebCore4PathC2ERKS0_`

## remove `_ZN7WebCore4PathaSERKS0_`

## remove `_ZNK7WebCore4Path16fastBoundingRectEv`
