# libSceNKWebKit

## remove | `_ZN7WebCore19makeMapBetweenRectsERKNS_9FloatRectES2_` |

## add Unknown function info

- [WebCore::makeMapBetweenRects](../../../core/libs/prx/libSceNKWebKit/src/RectMap.cpp) - console execution and version equivalence are unverified. Uses the existing FloatRect and AffineTransform layouts and follows [AffineTransform.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/AffineTransform.cpp), including float size division before double scale multiplication, location-difference translation and nonfinite empty-size results. Unreadable guest rectangles throw instead of faulting. Closes when: measured on a PS5.
