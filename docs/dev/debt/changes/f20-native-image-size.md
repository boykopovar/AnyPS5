# libSceNKWebKit

## add Unknown function info

- [WebCore::nativeImageSize](../../../core/libs/prx/libSceNKWebKit/src/NativeImageSize.cpp) - console execution and version equivalence are unverified. Follows the null/image-surface path in [NativeImageCairo.cpp](https://github.com/WebKit/WebKit/blob/73a35b43be7ae44c084885bd3fa4b403e59723c8/Source/WebCore/platform/graphics/cairo/NativeImageCairo.cpp) and that revision's CairoUtilities.cpp, using the existing one-pointer RefPtr and IntSize layouts. Non-image Cairo surfaces throw until the console's accelerated backend configuration is established; unreadable RefPtr storage throws instead of faulting. A nonnull surface must be a live opaque Cairo handle, as in the underlying Cairo exports. Closes when: measured on a PS5.
