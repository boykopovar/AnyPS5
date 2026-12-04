#include "prx/libSceNKWebKit/include/WtfCairoExports.hpp"
#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "failed: %s\n", what);
        std::exit(1);
    }
}

void APS5_VABI Count(void* counter) {
    ++*static_cast<int*>(counter);
}

CairoSurface* Watched(const CairoUserDataKey& key, int& released) {
    CairoSurface* surface = cairo_image_surface_create(0, 4, 4);
    Require(cairo_surface_status(surface) == 0, "surface");
    Require(cairo_surface_set_user_data(surface, &key, &released, Count) == 0, "user data");
    return surface;
}

}

int main() {
    static const CairoUserDataKey key{};

    int surfaceReleased = 0;
    CairoSurface* surface = Watched(key, surfaceReleased);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(surface);
    cairo_surface_destroy(surface);
    Require(surfaceReleased == 0, "surface kept by the added reference");
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(surface);
    Require(surfaceReleased == 1, "surface released");

    int targetReleased = 0;
    CairoSurface* target = Watched(key, targetReleased);
    CairoContext* context = cairo_create(target);
    cairo_surface_destroy(target);
    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(context);
    cairo_destroy(context);
    Require(targetReleased == 0, "context kept by the added reference");
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(context);
    Require(targetReleased == 1, "context released");

    _ZN3WTF12refIfNotNullI6_cairoEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI6_cairoEEvPT_(nullptr);
    _ZN3WTF12refIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
    _ZN3WTF14derefIfNotNullI14_cairo_surfaceEEvPT_(nullptr);
    return 0;
}
