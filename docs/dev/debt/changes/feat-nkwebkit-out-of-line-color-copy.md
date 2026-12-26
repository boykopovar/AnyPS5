# libSceNKWebKit

## change [Out-of-line colors]

- [Out-of-line colors](../../../core/libs/prx/libSceNKWebKit/src/WebCoreColor.cpp) (libSceNKWebKit) - the `WebCore::Color` copy and move constructors and assignments follow the pinned [Color.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/Color.cpp) for out-of-line values, assuming a 4-byte reference count followed by four floats; neither is compared with a console module. `colorWithAlpha`, `darkened`, `lightened`, `lightness` and `luminance` still throw for them.
