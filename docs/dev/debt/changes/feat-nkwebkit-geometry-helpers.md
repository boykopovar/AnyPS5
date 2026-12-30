# libSceNKWebKit

## add Functional

- [WebCore::findIntersection](../../../core/libs/prx/libSceNKWebKit/src/WebCoreGeometry.cpp) (libSceNKWebKit) - the five references to 8-byte points and the boolean result are unverified on console. [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/GeometryUtilities.cpp) and [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/GeometryUtilities.cpp#L45-L82) treat a repeated point as a vertical line. From SDK 9.00 [616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/GeometryUtilities.cpp#L57-L74) returns false when the determinant is zero. Rounding near parallel lines may differ if the console fuses products and sums. Unreadable inputs throw. Only a successful intersection needs writable output. Closes after console comparisons across SDK 9.00.

- [WebCore::makeMapBetweenRects](../../../core/libs/prx/libSceNKWebKit/src/WebCoreAffineTransform.cpp) (libSceNKWebKit) - the 48-byte affine return and floating-point behavior are unverified on console. [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/transforms/AffineTransform.cpp#L254-L260), [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/transforms/AffineTransform.cpp#L253-L259) and [616](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/AffineTransform.cpp#L231-L237) translate by the location difference and scale by float size ratios. A zero source extent can produce infinities and NaNs. Each rectangle spans 20 bytes on SDK 0 or 6–8 and 16 bytes otherwise. Unreadable inputs throw. Closes after console checks of both layouts.

## remove `_ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_`

## remove `_ZN7WebCore19makeMapBetweenRectsERKNS_9FloatRectES2_`
