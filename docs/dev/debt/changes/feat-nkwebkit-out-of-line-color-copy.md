# libSceNKWebKit

## change [Out-of-line colors]

- [Out-of-line colors](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColor.cpp) (libSceNKWebKit) - copy, move, `colorWithAlpha`, `darkened`, `lightened`, `lightness` and `luminance` follow the pinned [Color.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/Color.cpp) and [ColorConversion.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/ColorConversion.h), assuming a 4-byte reference count followed by four floats. Not compared with a console module; a console build that fuses matrix products into FMA may differ in the last bit. Where the pinned CSS gamut mapping bisection never terminates, `darkened`, `lightened` and `lightness` throw.
