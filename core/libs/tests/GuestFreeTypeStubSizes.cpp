#include "FreeTypeFontFixture.hpp"
#ifdef ANYPS5_FREETYPE_OL
#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#define StubSetCharSizes sceFreeTypeOlStubSetCharSizes_nid_no_patch
#define StubSetPixelSizes sceFreeTypeOlStubSetPixelSizes_nid_no_patch
#else
#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#define StubSetCharSizes ft_stub_set_char_sizes_nid_postfix
#define StubSetPixelSizes ft_stub_set_pixel_sizes_nid_postfix
#endif

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SIZES_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType stub size check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static void CheckMetrics(const GuestSizeRec& actual, const FT_Size_Metrics& expected) {
    Require(actual.metrics.x_ppem == expected.x_ppem && actual.metrics.y_ppem == expected.y_ppem);
    Require(actual.metrics.x_scale == expected.x_scale && actual.metrics.y_scale == expected.y_scale);
    Require(actual.metrics.ascender == expected.ascender && actual.metrics.descender == expected.descender);
    Require(actual.metrics.height == expected.height && actual.metrics.max_advance == expected.max_advance);
}

static void Request(FT_Face face, FT_Long width, FT_Long height, FT_UInt horizontal, FT_UInt vertical) {
    FT_Size_RequestRec request{FT_SIZE_REQUEST_TYPE_NOMINAL, width, height, horizontal, vertical};
    Require(FT_Request_Size(face, &request) == 0);
}

static void CheckAutohintedGlyph(GuestFaceRec* guest, FT_Face native) {
    Require(FT_Load_Glyph_nid_postfix(guest, 1, FT_LOAD_FORCE_AUTOHINT) == 0);
    Require(FT_Load_Glyph(native, 1, FT_LOAD_FORCE_AUTOHINT) == 0);
    const auto& actual = guest->glyph->metrics;
    const FT_Glyph_Metrics& expected = native->glyph->metrics;
    Require(actual.width == expected.width && actual.height == expected.height);
    Require(actual.horiBearingX == expected.horiBearingX && actual.horiBearingY == expected.horiBearingY);
    Require(actual.horiAdvance == expected.horiAdvance);
}

int main() {
    std::vector<unsigned char> bytes = SquareGlyphFont(0x41, 600);
    FT_Library library = nullptr;
    FT_Face native = nullptr;
    GuestLibrary* guestLibrary = nullptr;
    GuestFaceRec* guest = nullptr;
    Require(FT_Init_FreeType(&library) == 0);
    Require(FT_New_Memory_Face(library, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &native) == 0);
    Require(FT_Init_FreeType_nid_postfix(&guestLibrary) == 0);
    Require(FT_New_Memory_Face_nid_postfix(guestLibrary, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &guest) == 0);
    GuestSizeRec* size = guest->size;

    Require(StubSetCharSizes(size, 768, 1280, 96, 144) == 0);
    Request(native, 768, 1280, 96, 144);
    CheckMetrics(*size, native->size->metrics);
    Require(size->face == guest && guest->size == size);

    Require(StubSetCharSizes(size, 1024, 832, 110, 0) == 0);
    Request(native, 1024, 832, 110, 110);
    CheckMetrics(*size, native->size->metrics);

    Require(StubSetCharSizes(size, 1024, 832, 0, 130) == 0);
    Request(native, 1024, 832, 130, 130);
    CheckMetrics(*size, native->size->metrics);

    Require(StubSetCharSizes(size, 2048, 1536, 0, 0) == 0);
    Request(native, 2048, 1536, 72, 72);
    CheckMetrics(*size, native->size->metrics);

    Require(StubSetCharSizes(size, 32, 32, 72, 72) == 0);
    Request(native, 32, 32, 72, 72);
    CheckMetrics(*size, native->size->metrics);
    Require(FT_Set_Char_Size(native, 32, 32, 72, 72) == 0);
    Require(size->metrics.x_scale != native->size->metrics.x_scale);

    Require(StubSetPixelSizes(size, 37, 53) == 0);
    Require(FT_Set_Pixel_Sizes(native, 37, 53) == 0);
    CheckMetrics(*size, native->size->metrics);

    Require(StubSetPixelSizes(size, 0x04000000u + 21, 0x04000000u + 19) == 0);
    Require(FT_Set_Pixel_Sizes(native, 21, 19) == 0);
    CheckMetrics(*size, native->size->metrics);

    Require(FT_Set_Pixel_Sizes_nid_postfix(guest, 20, 20) == 0);
    Require(FT_Set_Pixel_Sizes(native, 20, 20) == 0);
    CheckAutohintedGlyph(guest, native);
    const auto smallHeight = guest->glyph->metrics.height;
    Require(StubSetPixelSizes(size, 60, 60) == 0);
    Require(FT_Set_Pixel_Sizes(native, 60, 60) == 0);
    CheckAutohintedGlyph(guest, native);
    const auto largeHeight = guest->glyph->metrics.height;
    Require(StubSetCharSizes(size, 40 * 64, 40 * 64, 72, 72) == 0);
    Request(native, 40 * 64, 40 * 64, 72, 72);
    CheckAutohintedGlyph(guest, native);
    Require(smallHeight < guest->glyph->metrics.height && guest->glyph->metrics.height < largeHeight);

    GuestSizeRec* second = nullptr;
    FT_Size nativeSecond = nullptr;
    Require(FT_New_Size_nid_postfix(guest, &second) == 0);
    Require(FT_New_Size(native, &nativeSecond) == 0);
    Require(FT_Activate_Size_nid_postfix(second) == 0);
    Require(FT_Activate_Size(nativeSecond) == 0);
    const auto firstScale = size->metrics.x_scale;
    Require(StubSetPixelSizes(second, 64, 48) == 0);
    Require(FT_Set_Pixel_Sizes(native, 64, 48) == 0);
    CheckMetrics(*second, nativeSecond->metrics);
    Require(guest->size == second && size->metrics.x_scale == firstScale);

    Require(FT_Done_FreeType_nid_postfix(guestLibrary) == 0);
    Require(FT_Done_FreeType(library) == 0);
}
