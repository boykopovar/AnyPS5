# libSceNKWebKit

## remove | `_ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_` |

## add Unknown function info

- [WebCore::findIntersection](../../../core/libs/prx/libSceNKWebKit/src/LineIntersection.cpp) - console execution and version equivalence are unverified. Uses the established eight-byte FloatPoint ABI and follows [GeometryUtilities.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/GeometryUtilities.cpp). Intersects infinite lines rather than bounded segments; parallel or degenerate lines leave the output untouched. Inaccessible accessed guest memory throws instead of faulting. Closes when: measured on a PS5.
