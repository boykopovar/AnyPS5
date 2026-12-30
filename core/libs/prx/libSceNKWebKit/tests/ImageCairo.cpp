#include "prx/libcairo/include/Surface.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>

namespace {

constexpr int Argb32 = 0;
constexpr int Rgb24 = 1;
constexpr int Alpha8 = 2;
constexpr CairoUserDataKey key{};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "WKImage Cairo check failed at line %u\n", location.line());
    std::abort();
}

void APS5_VABI CountDestruction(void* data) {
    ++*static_cast<int*>(data);
}

CairoSurface* Export(const void* image, int width, int height) {
    Require(image && WKGetTypeID(image) == WKImageGetTypeID());
    const auto size = WKImageGetSize(image);
    Require(size.width == width && size.height == height);
    auto* surface = WKImageCreateCairoSurface(image);
    Require(surface && cairo_surface_status(surface) == 0);
    Require(cairo_image_surface_get_format(surface) == Argb32);
    Require(cairo_image_surface_get_width(surface) == width && cairo_image_surface_get_height(surface) == height);
    Require(cairo_image_surface_get_stride(surface) >= width * 4);
    return surface;
}

std::uint32_t Pixel(CairoSurface* surface, int x, int y) {
    cairo_surface_flush(surface);
    const auto* bytes = cairo_image_surface_get_data(surface);
    Require(bytes != nullptr);
    std::uint32_t pixel;
    std::memcpy(&pixel, bytes + y * cairo_image_surface_get_stride(surface) + x * 4, sizeof(pixel));
    return pixel;
}

void CheckExports(unsigned options, bool sameSurface) {
    const void* image = WKImageCreate(NKWebKit::SizeValue{3.9, 2.5}, options);
    auto* first = Export(image, 3, 2);
    Require(Pixel(first, 0, 0) == 0 && Pixel(first, 2, 1) == 0);
    int destroyed = 0;
    Require(cairo_surface_set_user_data(first, &key, &destroyed, CountDestruction) == 0);
    cairo_surface_set_device_scale(first, 2, 3);
    auto* second = Export(image, 3, 2);
    Require((first == second) == sameSurface);
    double x = 0;
    double y = 0;
    cairo_surface_get_device_scale(second, &x, &y);
    Require(sameSurface ? x == 2 && y == 3 : x == 1 && y == 1);

    cairo_surface_flush(first);
    constexpr std::uint32_t color = 0x80402010;
    auto* bytes = cairo_image_surface_get_data(first);
    std::memcpy(bytes + cairo_image_surface_get_stride(first) + 8, &color, sizeof(color));
    cairo_surface_mark_dirty_rectangle(first, 2, 1, 1, 1);
    Require(Pixel(second, 2, 1) == color);
    cairo_surface_set_device_scale(second, 1, 1);
    const auto* snapshot = WKImageCreateFromCairoSurface(second, 0);
    Require(snapshot != nullptr);
    WKRelease(image);
    Require(destroyed == 0);
    cairo_surface_destroy(first);
    Require(destroyed == (sameSurface ? 0 : 1));
    Require(Pixel(second, 2, 1) == color);
    cairo_surface_destroy(second);
    Require(destroyed == 1);
    auto* copy = Export(snapshot, 3, 2);
    Require(Pixel(copy, 2, 1) == color);
    cairo_surface_destroy(copy);
    WKRelease(snapshot);
}

void CheckImport(unsigned options, bool sameSurface) {
    alignas(4) unsigned char pixels[16] = {0x40, 0xff, 0, 0, 0xaa, 0xaa, 0xaa, 0xaa, 0, 0x80, 0, 0};
    auto* source = cairo_image_surface_create_for_data(pixels, Alpha8, 2, 2, 8);
    Require(source && cairo_surface_status(source) == 0);
    int destroyed = 0;
    Require(cairo_surface_set_user_data(source, &key, &destroyed, CountDestruction) == 0);
    const void* image = WKImageCreateFromCairoSurface(source, options);
    Require(image && destroyed == 0);
    cairo_surface_flush(source);
    std::memset(pixels, 0, sizeof(pixels));
    cairo_surface_mark_dirty_rectangle(source, 0, 0, 2, 2);
    cairo_surface_destroy(source);
    Require(destroyed == 1);
    auto* first = Export(image, 2, 2);
    auto* second = Export(image, 2, 2);
    Require((first == second) == sameSurface);
    cairo_surface_destroy(first);
    Require(Pixel(second, 0, 0) == 0x40000000u && Pixel(second, 1, 0) == 0xff000000u);
    Require(Pixel(second, 0, 1) == 0 && Pixel(second, 1, 1) == 0x80000000u);
    cairo_surface_destroy(second);
    auto* again = Export(image, 2, 2);
    WKRelease(image);
    Require(Pixel(again, 1, 1) == 0x80000000u);
    cairo_surface_destroy(again);
}

void CheckColorAndScale() {
    std::uint32_t pixels[12];
    for (auto& pixel : pixels) pixel = 0x00112233u;
    auto* source = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels), Rgb24, 12, 1, 48);
    Require(source && cairo_surface_status(source) == 0);
    cairo_surface_set_device_scale(source, 2, 1);
    const void* image = WKImageCreateFromCairoSurface(source, 0);
    cairo_surface_destroy(source);
    auto* result = Export(image, 12, 1);
    Require(Pixel(result, 2, 0) == 0xff112233u);
    Require(Pixel(result, 10, 0) == 0);
    cairo_surface_destroy(result);
    WKRelease(image);
}

void CheckInvalidInputs() {
    Require(!WKImageCreateFromCairoSurface(nullptr, 0));
    for (int width : {0, -1, 32768}) {
        auto* source = cairo_image_surface_create(Argb32, width, 1);
        Require(source && !WKImageCreateFromCairoSurface(source, 0));
        cairo_surface_destroy(source);
    }
    Require(!WKImageCreate(NKWebKit::SizeValue{0.5, 2}, 0));
    Require(!WKImageCreate(NKWebKit::SizeValue{2, -1}, 1));
    Require(!WKImageCreate(NKWebKit::SizeValue{32768, 1}, 0));
    const auto rejected = [](const void* ref) {
        try {
            WKImageCreateCairoSurface(ref);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const auto* string = WKStringCreateWithUTF8CString("image");
    Require(rejected(nullptr) && rejected(string));
    WKRelease(string);
}

}

int main(int argc, char** argv) {
    const auto sdk = argc > 1 ? static_cast<std::uint32_t>(std::strtoul(argv[1], nullptr, 16)) : 0u;
    ProgramSdkVersion::Set(sdk);
    const bool reuse = sdk >= 0x09000000u;
    CheckExports(0, reuse);
    CheckExports(1, false);
    CheckExports(2, reuse);
    CheckExports(3, false);
    CheckImport(0, reuse);
    CheckImport(1, false);
    CheckColorAndScale();
    CheckInvalidInputs();
    return 0;
}
