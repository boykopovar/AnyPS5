# libSceNKWebKit

## add Functional

- [WTF cairo reference helpers](../../../core/libs/prx/libSceNKWebKit/src/WtfCairoRefs.cpp): `refIfNotNull` and `derefIfNotNull` for `cairo_t` and `cairo_surface_t` are adapted from the linked upstream revision and call the guest `libcairo` exports. Console behavior has not been measured.
- [Bundle page overlay fade fraction](../../../core/libs/prx/libSceNKWebKit/src/BundlePageOverlay.cpp): `WKBundlePageOverlayFractionFadedIn` returns 1 for every overlay, as the linked upstream revision does. Console behavior has not been measured.
