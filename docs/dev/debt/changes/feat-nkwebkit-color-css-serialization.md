# libSceNKWebKit

## change [WebCore color space conversions and serialization]

- [WebCore color space conversions and serialization](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColorSpaces.cpp) (libSceNKWebKit) - Console ABI unverified. For SDK 6 and later, CSS and render-tree serialization throw for out-of-line colors and UseColorFunctionSerialization. Only the 3.20 list includes colorSpaceAndComponents. The [610 pair](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/Color.cpp#L156-L161) is inferred as 20 bytes for SDKs 3 through 5. Other SDKs including zero throw. Other conversions follow [ColorConversion.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/ColorConversion.cpp) and [ColorSerialization.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/ColorSerialization.cpp). Unfused matrix products can differ in the last bit.

## remove `_ZN7WebCore19serializationForCSSERKNS_5ColorE`

## remove `_ZN7WebCore32serializationForRenderTreeAsTextERKNS_5ColorE`
