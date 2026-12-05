#include "prx/libSceNKWebKit/include/RefPtrCairoExports.hpp"
#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Surface.hpp"

extern "C" {

void APS5_VABI _ZN3WTF12refIfNotNullI6_cairoEEvPT_(CairoContext* context) {
    if (context) CairoReference_nid_no_patch(context);
}

void APS5_VABI _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(CairoContext* context) {
    if (context) CairoDestroy_nid_no_patch(context);
}

void APS5_VABI _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(CairoSurface* surface) {
    if (surface) CairoSurfaceReference_nid_no_patch(surface);
}

void APS5_VABI _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(CairoSurface* surface) {
    if (surface) CairoSurfaceDestroy_nid_no_patch(surface);
}

}
