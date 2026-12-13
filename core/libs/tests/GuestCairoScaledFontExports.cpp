#include "prx/libcairo/include/ScaledFont.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <type_traits>

static_assert(std::is_same_v<decltype(&cairo_scaled_font_reference), CairoScaledFont* (APS5_VABI*)(CairoScaledFont*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_destroy), void (APS5_VABI*)(CairoScaledFont*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_status), int (APS5_VABI*)(CairoScaledFont*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_get_font_matrix),
                             void (APS5_VABI*)(CairoScaledFont*, CairoMatrix*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_get_ctm),
                             void (APS5_VABI*)(CairoScaledFont*, CairoMatrix*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_extents),
                             void (APS5_VABI*)(CairoScaledFont*, CairoFontExtents*)>);
static_assert(std::is_same_v<decltype(&cairo_scaled_font_text_extents),
                             void (APS5_VABI*)(CairoScaledFont*, const char*, CairoTextExtents*)>);
static_assert(std::is_same_v<decltype(&cairo_ft_scaled_font_lock_face),
                             FreeType::GuestFaceRec* (APS5_VABI*)(CairoScaledFont*)>);
static_assert(std::is_same_v<decltype(&cairo_ft_scaled_font_unlock_face), void (APS5_VABI*)(CairoScaledFont*)>);

namespace {

template <class Callback>
bool RejectsNullHandle(Callback&& callback, const char* label) {
    errno = EDOM;
    bool rejected = false;
    try {
        callback();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    if (!rejected || errno != EDOM) {
        std::fprintf(stderr, "scaled font PRX null-%s ABI failed\n", label);
        return false;
    }
    return true;
}

template <class T>
bool Unmodified(const T& actual, const T& expected, const char* label) {
    if (std::memcmp(&actual, &expected, sizeof(T)) != 0) {
        std::fprintf(stderr, "scaled font PRX null-%s modified sentinel output\n", label);
        return false;
    }
    return true;
}

}

int main() {
    errno = EDOM;
    if (cairo_scaled_font_reference(nullptr) != nullptr || errno != EDOM) {
        std::fputs("scaled font PRX null-reference ABI failed\n", stderr);
        return EXIT_FAILURE;
    }
    cairo_scaled_font_destroy(nullptr);
    if (errno != EDOM) {
        std::fputs("scaled font PRX null-destroy ABI failed\n", stderr);
        return EXIT_FAILURE;
    }
    if (cairo_scaled_font_status(nullptr) != 7 || errno != EDOM) {
        std::fputs("scaled font PRX null-status ABI failed\n", stderr);
        return EXIT_FAILURE;
    }

    const CairoMatrix expectedMatrix{1.5, -2.5, 3.5, -4.5, 5.5, -6.5};
    CairoMatrix fontMatrix = expectedMatrix;
    if (!RejectsNullHandle([&] { cairo_scaled_font_get_font_matrix(nullptr, &fontMatrix); }, "get-font-matrix") ||
        !Unmodified(fontMatrix, expectedMatrix, "get-font-matrix")) {
        return EXIT_FAILURE;
    }

    CairoMatrix ctm = expectedMatrix;
    if (!RejectsNullHandle([&] { cairo_scaled_font_get_ctm(nullptr, &ctm); }, "get-ctm") ||
        !Unmodified(ctm, expectedMatrix, "get-ctm")) {
        return EXIT_FAILURE;
    }

    const CairoFontExtents expectedFontExtents{10.5, 2.5, 13.0, 8.5, 1.5};
    CairoFontExtents fontExtents = expectedFontExtents;
    if (!RejectsNullHandle([&] { cairo_scaled_font_extents(nullptr, &fontExtents); }, "extents") ||
        !Unmodified(fontExtents, expectedFontExtents, "extents")) {
        return EXIT_FAILURE;
    }

    const CairoTextExtents expectedTextExtents{1.25, -9.5, 12.5, 11.0, 14.25, 0.5};
    CairoTextExtents textExtents = expectedTextExtents;
    if (!RejectsNullHandle([&] { cairo_scaled_font_text_extents(nullptr, "abc", &textExtents); }, "text-extents") ||
        !Unmodified(textExtents, expectedTextExtents, "text-extents")) {
        return EXIT_FAILURE;
    }

    if (!RejectsNullHandle([] { static_cast<void>(cairo_ft_scaled_font_lock_face(nullptr)); }, "ft-lock-face") ||
        !RejectsNullHandle([] { cairo_ft_scaled_font_unlock_face(nullptr); }, "ft-unlock-face")) {
        return EXIT_FAILURE;
    }

    std::puts("scaled font exported PRX ABI PASS");
    return EXIT_SUCCESS;
}
