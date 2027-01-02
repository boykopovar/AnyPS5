#include "prx/libSceAgcDriver/Execution/include/TrophyOverlay.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include <algorithm>
#include <cmath>
#include <array>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace AgcDriver {

bool TrophyText(OverlayLayout& layout, std::u32string_view points, int x, int y, int size, std::uint32_t color) {
    const bool bold = size == 3;
#ifdef _WIN32
    std::array<char, MAX_PATH> root{};
    const auto length = GetSystemWindowsDirectoryA(root.data(), static_cast<UINT>(root.size()));
    if (!length || length >= root.size()) return false;
    const auto directory = std::string(root.data()) + "/Fonts/";
    const std::array paths{bold ? "segoeuib.ttf" : "segoeui.ttf", "YuGothM.ttc", "msyh.ttc", "malgun.ttf", "seguisym.ttf", "seguiemj.ttf"};
#elif defined(__APPLE__)
    const std::string directory = "/System/Library/Fonts/";
    const std::array paths{bold ? "Supplemental/Arial Bold.ttf" : "Supplemental/Arial.ttf", "Hiragino Sans GB.ttc", "AppleSDGothicNeo.ttc", "Apple Symbols.ttf"};
#else
    const std::string directory = "/usr/share/fonts/";
    const std::array paths{
        bold ? "truetype/dejavu/DejaVuSans-Bold.ttf" : "truetype/dejavu/DejaVuSans.ttf",
        bold ? "dejavu-sans-fonts/DejaVuSans-Bold.ttf" : "dejavu-sans-fonts/DejaVuSans.ttf",
        bold ? "TTF/DejaVuSans-Bold.ttf" : "TTF/DejaVuSans.ttf",
        bold ? "truetype/DejaVuSans-Bold.ttf" : "truetype/DejaVuSans.ttf",
        bold ? "truetype/noto/NotoSans-Bold.ttf" : "truetype/noto/NotoSans-Regular.ttf",
        bold ? "noto/NotoSans-Bold.ttf" : "noto/NotoSans-Regular.ttf",
        "opentype/noto/NotoSansCJK-Regular.ttc",
        "noto-cjk/NotoSansCJK-Regular.ttc",
        "google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc",
        "truetype/noto/NotoSansSymbols2-Regular.ttf",
        "noto/NotoSansSymbols2-Regular.ttf",
    };
#endif
    FT_Library library = nullptr;
    if (FT_Init_FreeType(&library)) return false;
    std::unique_ptr<FT_LibraryRec_, decltype(&FT_Done_FreeType)> owner(library, FT_Done_FreeType);
    using Face = std::unique_ptr<FT_FaceRec_, decltype(&FT_Done_Face)>;
    std::vector<Face> fonts;
    fonts.reserve(paths.size());
    for (const auto* path : paths) {
        FT_Face face = nullptr;
        if (FT_New_Face(library, (directory + path).c_str(), 0, &face)) continue;
        fonts.emplace_back(face, FT_Done_Face);
        if (std::all_of(points.begin(), points.end(), [&](char32_t point) {
            return std::any_of(fonts.begin(), fonts.end(), [&](const auto& font) { return FT_Get_Char_Index(font.get(), point) != 0; });
        })) break;
    }
    if (fonts.empty()) return false;
    const auto select = [&](char32_t point) {
        for (const auto& font : fonts) {
            if (FT_Get_Char_Index(font.get(), point)) return font.get();
        }
        return fonts.front().get();
    };
    const auto& box = layout.bounds;
    const auto px = [&](int n) { return static_cast<int>(std::lround(n * box.width / 500.0)); };
    const int right = box.x + px(480);
    int pen = box.x + px(x);
    const int baseline = box.y + px(y + (bold ? 24 : 16));
    const auto resize = [&](int pixels) {
        for (const auto& font : fonts) {
            if (FT_Set_Pixel_Sizes(font.get(), 0, std::max(1, px(pixels)))) return false;
        }
        return true;
    };
    const auto width = [&](std::u32string_view line) {
        int total = 0;
        for (auto c : line) {
            const auto face = select(c);
            if (!FT_Load_Char(face, c, FT_LOAD_DEFAULT)) total += static_cast<int>(face->glyph->advance.x >> 6);
        }
        return total;
    };
    if (!resize(bold ? 30 : 21)) return false;
    if (bold && width(points) > right - pen && !resize(23)) return false;
    std::u32string line(points);
    if (width(line) > right - pen) {
        const int available = right - pen - width(U"\u2026");
        int used = 0;
        std::size_t count = 0;
        for (auto c : points) {
            used += width({&c, 1});
            if (used > available) break;
            ++count;
        }
        line.resize(count);
        line += U"\u2026";
    }
    for (auto c : line) {
        const auto face = select(c);
        if (FT_Load_Char(face, c, FT_LOAD_RENDER)) continue;
        const auto& glyph = *face->glyph;
        const auto& bitmap = glyph.bitmap;
        if (bitmap.pixel_mode == FT_PIXEL_MODE_GRAY) {
            for (unsigned row = 0; row < bitmap.rows; ++row) {
                const int top = baseline - glyph.bitmap_top + static_cast<int>(row);
                if (top < box.y || top >= box.y + box.height) continue;
                const auto* data = bitmap.buffer + static_cast<std::ptrdiff_t>(row) * bitmap.pitch;
                for (unsigned i = 0; i < bitmap.width;) {
                    const auto alpha = data[i];
                    unsigned end = i + 1;
                    while (end < bitmap.width && data[end] == alpha) ++end;
                    const int left = pen + glyph.bitmap_left + static_cast<int>(i);
                    const int w = std::min(right - left, static_cast<int>(end - i));
                    if (alpha && left >= box.x && w > 0) layout.rects.push_back({left, top, w, 1, (color & 0xffffffu) | (std::uint32_t{alpha} << 24)});
                    i = end;
                }
            }
        }
        pen += static_cast<int>(glyph.advance.x >> 6);
    }
    return true;
}

}
