# libSceNKWebKit

## change [WebCore color space conversions and serialization]

- [WebCore color space conversions and serialization](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColorSpaces.cpp) (libSceNKWebKit) - not checked against a console module. Out-of-line colors throw in the `Color` overloads of `serializationForCSS` and `serializationForRenderTreeAsText`, which decode the 11.x packing `WebCoreColor.cpp` uses and serialize colors flagged `UseColorFunctionSerialization` as Color function serialization describes; `Color::colorSpaceAndComponents` throws. The rest follows WebKit c55364d53f97 [ColorConversion.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/ColorConversion.cpp) and [ColorSerialization.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/ColorSerialization.cpp). Matrix products are not fused into FMA, so a console build that fuses them may differ in the last bit.

## remove `_ZN7WebCore19serializationForCSSERKNS_5ColorE`

## remove `_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE`

## add Functional

- [Color function serialization](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColorSpaces.cpp) (libSceNKWebKit) - not checked against a console module. For colors flagged `UseColorFunctionSerialization`, the `Color` overloads of `serializationForCSS` and `serializationForRenderTreeAsText` follow the pinned 11.x [ColorSerialization.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/ColorSerialization.cpp), converting the bytes to floats as the pinned 11.x [ColorConversion.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/ColorConversion.h) does.
