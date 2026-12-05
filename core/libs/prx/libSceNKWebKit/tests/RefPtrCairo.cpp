#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdio>
#include <cstdlib>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "RefPtrCairo check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct SurfaceFlag {
    int destroyed{0};
};

static void APS5_VABI DestroySurfaceFlag(void* data) {
    static_cast<SurfaceFlag*>(data)->destroyed += 1;
}

static constexpr int Argb32Format = 0;
static const CairoUserDataKey SurfaceKey{0};

static CairoSurface* TrackedSurface(SurfaceFlag& flag) {
    CairoSurface* surface = cairo_image_surface_create(Argb32Format, 2, 2);
    Require(surface != nullptr);
    Require(cairo_surface_status(surface) == 0);
    Require(cairo_surface_set_user_data(surface, &SurfaceKey, &flag, DestroySurfaceFlag) == 0);
    return surface;
}

static void SurfaceReferences() {
    SurfaceFlag flag;
    CairoSurface* surface = TrackedSurface(flag);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(surface);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(surface);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(surface);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(surface);
    Require(flag.destroyed == 0);
    Require(cairo_surface_status(surface) == 0);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(surface);
    Require(flag.destroyed == 1);
}

static void ContextReferences() {
    SurfaceFlag flag;
    CairoSurface* surface = TrackedSurface(flag);
    CairoContext* context = cairo_create(surface);
    Require(context != nullptr);
    cairo_surface_destroy(surface);
    Require(flag.destroyed == 0);
    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(context);
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(context);
    Require(flag.destroyed == 0);
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(context);
    Require(flag.destroyed == 1);
}

static void NullPointers() {
    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(nullptr);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
}

int main() {
    SurfaceReferences();
    ContextReferences();
    NullPointers();
    std::puts("RefPtrCairo tests passed");
    return 0;
}
