#include "prx/libSceFont/libSceFont.hpp"
#include "prx/libSceFontFt/libSceFontFt.hpp"
#include "tests/FontFixture.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <vector>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Font classic metrics check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

using FontFixture::BuildFont;
using FontFixture::Words;

static void* APS5_VABI Allocate(void*, std::uint32_t size) {
    return std::malloc(size);
}

static void APS5_VABI Release(void*, void* pointer) {
    std::free(pointer);
}

static std::vector<unsigned char> WithHead(std::vector<unsigned char> font, int flags) {
    for (std::size_t record = 12;; record += 16) {
        if (std::string_view(reinterpret_cast<const char*>(font.data() + record), 4) != "head") continue;
        const std::size_t head = static_cast<std::size_t>(font[record + 10]) << 8 | font[record + 11];
        const std::vector<unsigned char> bounds = Words({-100, -200, 900, 800});
        font[head + 17] = static_cast<unsigned char>(flags);
        std::copy(bounds.begin(), bounds.end(), font.begin() + static_cast<std::ptrdiff_t>(head + 36));
        return font;
    }
}

static std::vector<unsigned char> SizedFont(int headFlags) {
    return WithHead(BuildFont(3, {
        {"cmap", Words({0, 1, 3, 1, 0, 12, 4, 40, 0, 6, 4, 1, 2, 'A', 'V', 0xFFFF, 0, 'A', 'V', 0xFFFF, 1 - 'A', 2 - 'V', 1, 0, 0, 0})},
        {"glyf", Words({1, 100, 0, 400, 700, 3, 0, 0x0101, 0x0101, 100, 0, 300, 0, 0, 700, 0, -700})},
        {"kern", Words({0, 1, 0, 20, 1, 1, 6, 0, 0, 1, 2, -210})},
        {"loca", Words({0, 0, 17, 17})},
        {"maxp", Words({1, 0, 3, 4, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0})},
    }), headFlags);
}

static FontHandle Open(FontLibrary library, const std::vector<unsigned char>& data, float scale) {
    FontHandle font = nullptr;
    Require(sceFontOpenFontMemory(library, data.data(), static_cast<std::uint32_t>(data.size()), nullptr, &font) == SCE_FONT_OK);
    Require(sceFontSetScalePixel(font, scale, scale) == SCE_FONT_OK);
    return font;
}

static bool Pixels64(float value, int expected) {
    return value == static_cast<float>(expected) / 64.0f;
}

static void CheckSize(FontLibrary library, int headFlags, int width, int height, int advance, int maxAdvance, int baseline, int lineAdvance, int em) {
    const std::vector<unsigned char> data = SizedFont(headFlags);
    const FontHandle font = Open(library, data, 30.9f);
    FontGlyphMetrics glyph{};
    Require(sceFontGetCharGlyphMetrics(font, 'A', &glyph) == SCE_FONT_OK);
    Require(Pixels64(glyph.width, width) && Pixels64(glyph.height, height));
    Require(Pixels64(glyph.Horizontal.bearingY, height) && Pixels64(glyph.Horizontal.advance, advance));
    FontHorizontalLayout layout{};
    Require(sceFontGetHorizontalLayout(font, &layout) == SCE_FONT_OK);
    Require(Pixels64(layout.baselineOffset, baseline) && Pixels64(layout.lineAdvance, lineAdvance));
    FontMetrics metrics{};
    Require(sceFontGetFontMetrics(font, 1, &metrics) == SCE_FONT_OK);
    Require(Pixels64(metrics.ascender, baseline) && Pixels64(metrics.maxAdvance, maxAdvance) && Pixels64(metrics.emHeight, em));
    Require(sceFontCloseFont(font) == SCE_FONT_OK);
}

static void CheckKerning(FontLibrary library, FontRenderer renderer, int headFlags, float expected) {
    const std::vector<unsigned char> data = SizedFont(headFlags);
    const FontHandle font = Open(library, data, 30.9f);
    FontKerning kerning{};
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && kerning.offsetX == expected);
    Require(sceFontSetScalePixel(font, 100.0f, 100.0f) == SCE_FONT_OK);
    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    Require(sceFontSetupRenderScalePixel(font, 30.9f, 30.9f) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && kerning.offsetX == expected);
    Require(sceFontGetKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && kerning.offsetX == -21.0f);
    Require(sceFontSetResolutionDpi(font, 144, 96) == SCE_FONT_OK);
    Require(sceFontRebindRenderer(font) == SCE_FONT_OK);
    Require(sceFontSetupRenderScalePoint(font, 30.0f, 30.0f) == SCE_FONT_OK);
    FontKerning square{};
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &square) == SCE_FONT_OK && square.offsetX != 0.0f);
    Require(sceFontSetupRenderScalePoint(font, 0.0f, 30.0f) == SCE_FONT_OK);
    Require(sceFontGetRenderScaledKerning(font, 'A', 'V', &kerning) == SCE_FONT_OK && kerning.offsetX == square.offsetX);
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);
}

static void CheckComponents(const FontMemory* memory, FontLibrary library, FontRenderer renderer) {
    const std::vector<unsigned char> data = FontFixture::RoundedComponentFont(false);
    const FontHandle font = Open(library, data, 18.0f);
    const auto rounded = [](const FontGlyphMetrics& metrics) {
        return Pixels64(metrics.width, 474) && Pixels64(metrics.height, 1126) && Pixels64(metrics.Horizontal.bearingX, -20) &&
               Pixels64(metrics.Horizontal.bearingY, 1126) && Pixels64(metrics.Horizontal.advance, 576);
    };
    FontGlyphMetrics measured{};
    Require(sceFontGetCharGlyphMetrics(font, 'A', &measured) == SCE_FONT_OK && rounded(measured));
    Require(Pixels64(measured.Vertical.bearingX, -308) && Pixels64(measured.Vertical.bearingY, 13) && Pixels64(measured.Vertical.advance, 1152));

    FontGenerateGlyphDetail detail{};
    detail.id = 0x0FD3;
    detail.glyph_form = 1;
    detail.metrics_form = 1;
    FontGlyph glyph = nullptr;
    Require(sceFontGenerateCharGlyph(font, 'A', &detail, &glyph) == SCE_FONT_OK);
    const FontGlyphOutline* outline = sceFontGlyphRefersOutline(glyph);
    Require(outline && outline->points_cnt == 8);
    constexpr int expected[8][2] = {{-20, 0}, {-20, 806}, {326, 806}, {326, 0}, {108, 320}, {108, 1126}, {454, 1126}, {454, 320}};
    for (int point = 0; point < 8; ++point) {
        Require(Pixels64(outline->points_ptr[point].x, expected[point][0]) && Pixels64(outline->points_ptr[point].y, expected[point][1]));
    }
    Require(sceFontDeleteGlyph(memory, &glyph) == SCE_FONT_OK);

    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    Require(sceFontSetupRenderScalePixel(font, 18.0f, 18.0f) == SCE_FONT_OK);
    std::vector<std::uint8_t> pixels(64 * 64);
    FontRenderSurface surface{};
    sceFontRenderSurfaceInit(&surface, pixels.data(), 64, 1, 64, 64);
    for (int draw = 0; draw < 2; ++draw) {
        FontGlyphMetrics drawn{};
        FontRenderOutput output{};
        Require(sceFontRenderCharGlyphImageHorizontal(font, 'A', &surface, 10.0f, 40.0f, &drawn, &output) == SCE_FONT_OK && rounded(drawn));
        Require(output.UpdateRect.x == 9 && output.UpdateRect.y == 22 && output.UpdateRect.w == 9 && output.UpdateRect.h == 18);
        Require(pixels[30 * 64 + 12] == 255 && pixels[40 * 64 + 12] == 0);
    }
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);
}

static void CheckTypographicLineMetrics(FontLibrary library, int selection, float maxAdvance) {
    const std::vector<unsigned char> data = BuildFont(1, {{"OS/2", Words({4, 500, 400, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        selection, 0x20, 0x7E, 700, -300, 200, 900, 250, 0, 0, 0, 0, 0, 0, 0, 0, 0})}});
    const FontHandle font = Open(library, data, 100.0f);
    FontMetrics metrics{};
    Require(sceFontGetFontMetrics(font, 4, &metrics) == SCE_FONT_OK);
    Require(metrics.maxAdvance == maxAdvance && metrics.verticalAscender == 70.0f);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);
}

static void CheckDrawnVerticalMetrics(FontLibrary library, FontRenderer renderer, bool vertical, float slant) {
    const std::vector<unsigned char> data = FontFixture::RoundedComponentFont(false, vertical ? std::map<std::string, std::vector<unsigned char>>{
        {"vhea", Words({1, 0, 880, -120, 0, 1000, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1})}, {"vmtx", Words({1000, 50, 60, 70})}} :
        std::map<std::string, std::vector<unsigned char>>{});
    const FontHandle font = Open(library, data, 18.0f);
    Require(sceFontBindRenderer(font, renderer) == SCE_FONT_OK);
    Require(sceFontSetupRenderEffectSlant(font, slant) == SCE_FONT_OK);
    FontGlyphMetrics measured{};
    Require(sceFontGetRenderCharGlyphMetrics(font, 'A', &measured) == SCE_FONT_OK);
    Require(Pixels64(measured.Vertical.bearingX, -308) && Pixels64(measured.Vertical.bearingY, vertical ? 73 : 13) && Pixels64(measured.Vertical.advance, 1152));
    std::vector<std::uint8_t> pixels(64 * 64);
    FontRenderSurface surface{};
    sceFontRenderSurfaceInit(&surface, pixels.data(), 64, 1, 64, 64);
    for (int draw = 0; draw < 2; ++draw) {
        FontGlyphMetrics drawn{};
        FontRenderOutput output{};
        Require(sceFontRenderCharGlyphImageHorizontal(font, 'A', &surface, 10.0f, 40.0f, &drawn, &output) == SCE_FONT_OK);
        Require(std::memcmp(&drawn, &measured, sizeof(drawn)) == 0);
    }
    Require(sceFontUnbindRenderer(font) == SCE_FONT_OK);
    Require(sceFontCloseFont(font) == SCE_FONT_OK);
}

int main() {
    const FontMemoryInterface iface{Allocate, Release, nullptr, nullptr, nullptr, nullptr};
    FontMemory memory{};
    Require(sceFontMemoryInit(&memory, nullptr, 0, &iface, nullptr, nullptr, nullptr) == SCE_FONT_OK);
    FontLibrary library = nullptr;
    Require(sceFontCreateLibrary(&memory, sceFontSelectLibraryFt(0), &library) == SCE_FONT_OK);
    Require(sceFontSupportExternalFonts(library, 4, 0x52) == SCE_FONT_OK);
    FontRenderer renderer = nullptr;
    Require(sceFontCreateRenderer(&memory, sceFontSelectRendererFt(0), &renderer) == SCE_FONT_OK);
    CheckSize(library, 0, 593, 1384, 988, 989, 1582, 1977, 1977);
    CheckSize(library, 8, 596, 1389, 992, 992, 1587, 1984, 1983);
    CheckKerning(library, renderer, 0, -6.0f);
    CheckKerning(library, renderer, 8, -7.0f);
    CheckComponents(&memory, library, renderer);
    CheckTypographicLineMetrics(library, 0, 100.0f);
    CheckTypographicLineMetrics(library, 0x80, 100.0f);
    CheckDrawnVerticalMetrics(library, renderer, false, 0.0f);
    CheckDrawnVerticalMetrics(library, renderer, true, 0.0f);
    CheckDrawnVerticalMetrics(library, renderer, true, 0.25f);
    Require(sceFontDestroyRenderer(&renderer) == SCE_FONT_OK);
    Require(sceFontDestroyLibrary(&library) == SCE_FONT_OK);
    Require(sceFontMemoryTerm(&memory) == SCE_FONT_OK);
    std::puts("Font classic metrics tests passed");
    return 0;
}
