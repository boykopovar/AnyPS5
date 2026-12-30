# libSceNKWebKit

## change [WKImage size handling]

- [WKImage Cairo surfaces](../../../core/libs/prx/libSceNKWebKit/src/Image.cpp) use the SDK selector at creation. [Older WebImage](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebKit/Shared/WebImage.cpp#L32-L48) and [616 shareable images](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/WebProcess/GPU/graphics/ImageBufferShareableBitmapBackend.cpp#L135-L139) export distinct wrappers over one pixel allocation. [616 ordinary images](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/cairo/ImageBufferCairoSurfaceBackend.cpp#L92-L95) return the retained surface. Sharing is process-local. Import requires a live Cairo image. Empty or failed backings, dimensions above 32767 and unsupported surfaces return null. Closes when: PS5 checks establish SDK boundaries, shared-memory behavior and failure results.

## remove `WKImageCreateCairoSurface` | `1QfyjHj40es`

## remove `WKImageCreateFromCairoSurface` | `jJePHioTWw0`
