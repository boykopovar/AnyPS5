#include "prx/libSceNKWebKit/include/NativeImageSizeExports.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include <CairoBackend.h>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "native image size failure at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

int main() {
    const auto size = _ZN7WebCore15nativeImageSizeERKN3WTF6RefPtrI14_cairo_surfaceNS0_13DumbPtrTraitsIS2_EEEE;
    using Image = NKWebKit::WtfAbi::RefPtr<CairoSurface>;
    const Image nullImage{};
    const auto empty = size(nullImage);
    Require(empty.m_width == 0 && empty.m_height == 0);
    for (int format : {0, 1, 2, 3}) {
        Image image{cairo_image_surface_create(format, 37, 19)};
        Require(image.ptr && cairo_surface_status(image.ptr) == 0);
        for (int repetition = 0; repetition < 3; ++repetition) {
            const auto result = size(image);
            Require(result.m_width == 37 && result.m_height == 19);
        }
        Require(cairo_surface_status(image.ptr) == 0);
        cairo_surface_destroy(image.ptr);
    }
    Image zero{cairo_image_surface_create(0, 0, 0)};
    const auto zeroSize = size(zero);
    Require(zeroSize.m_width == 0 && zeroSize.m_height == 0);
    cairo_surface_destroy(zero.ptr);
    Image error{cairo_image_surface_create(-1, 1, 1)};
    const auto errorSize = size(error);
    Require(errorSize.m_width == 0 && errorSize.m_height == 0);
    cairo_surface_destroy(error.ptr);
    Image image{cairo_image_surface_create(0, 10, 10)};
    Image rectangle{cairo_surface_create_for_rectangle(image.ptr, 1, 2, 3, 4)};
    Require(cairo_surface_status(rectangle.ptr) == 0);
    const auto rectangleSize = size(rectangle);
    Require(rectangleSize.m_width == 0 && rectangleSize.m_height == 0);
    cairo_surface_destroy(rectangle.ptr);
    auto* recording = aps5_cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr);
    Require(aps5_cairo_surface_status(recording) == CAIRO_STATUS_SUCCESS);
    Image recordingImage{reinterpret_cast<CairoSurface*>(recording)};
    bool threw = false;
    try { static_cast<void>(size(recordingImage)); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
    aps5_cairo_surface_destroy(recording);
    cairo_surface_destroy(image.ptr);
    const auto* invalid = reinterpret_cast<const Image*>(0x10);
    threw = false;
    try { static_cast<void>(size(*invalid)); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
}
