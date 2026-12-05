# libSceNKWebKit

## add Functional

- [WTF::refIfNotNull and WTF::derefIfNotNull for cairo_t and cairo_surface_t](../../../core/libs/prx/libSceNKWebKit/src/RefPtrCairo.cpp) (libSceNKWebKit) - not compared with a console module and no title was seen calling them. The exported names are the `template<> void` specializations of WebKit 741a45753b41 [RefPtrCairo.cpp](https://github.com/WebKit/WebKit/blob/741a45753b4166b5a9de3b4ca8701361e34b8a8f/Source/WebCore/platform/graphics/cairo/RefPtrCairo.cpp#L28-L50), which the pinned 11.x source later moved into `DefaultRefDerefTraits`: a non-null pointer goes to `cairo_reference`, `cairo_destroy`, `cairo_surface_reference` or `cairo_surface_destroy` of this project's `libcairo`, and a null pointer does nothing.
