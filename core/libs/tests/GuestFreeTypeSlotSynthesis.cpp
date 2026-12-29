#include "FontFixture.hpp"
#include "FreeTypeFontFixture.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_BITMAP_H
#include FT_OUTLINE_H
#include FT_SYNTHESIS_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType slot synthesis check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

struct SlotPair {
    std::vector<unsigned char> bytes;
    GuestFace guest;
    FT_Face oracle = nullptr;

    SlotPair(GuestLibrary& library, FT_Library nativeLibrary, std::vector<unsigned char> font) : bytes(std::move(font)) {
        guest.library = &library;
        Require(FT_New_Memory_Face(library.host, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &guest.host) == 0);
        Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0);
        Require(FT_Set_Pixel_Sizes(guest.host, 18, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 18, 18) == 0);
        Require(FT_Load_Glyph(guest.host, 1, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(oracle, 1, FT_LOAD_DEFAULT) == 0);
        SyncFace(guest);
    }

    ~SlotPair() {
        Require(FT_Done_Face(guest.host) == 0);
        Require(FT_Done_Face(oracle) == 0);
    }

    void Matches() const {
        const GuestGlyphSlotRec& actual = guest.slot;
        const FT_GlyphSlot expected = oracle->glyph;
        Require(actual.format == static_cast<std::uint32_t>(expected->format));
        Require(actual.advance.x == expected->advance.x && actual.advance.y == expected->advance.y);
        Require(actual.metrics.width == expected->metrics.width && actual.metrics.height == expected->metrics.height);
        Require(actual.metrics.horiAdvance == expected->metrics.horiAdvance && actual.metrics.horiBearingX == expected->metrics.horiBearingX);
        Require(actual.metrics.horiBearingY == expected->metrics.horiBearingY && actual.metrics.vertAdvance == expected->metrics.vertAdvance);
        Require(actual.outline.n_points == expected->outline.n_points && actual.outline.n_contours == expected->outline.n_contours);
        for (std::uint16_t index = 0; index < expected->outline.n_points; ++index) {
            Require(actual.outline.points[index].x == expected->outline.points[index].x);
            Require(actual.outline.points[index].y == expected->outline.points[index].y);
        }
        Require(guest.host->glyph->outline.n_points == expected->outline.n_points);
    }
};

static void EditSlots(SlotPair& pair) {
    const auto edit = [](auto& slot) {
        slot.advance.x += 128;
        slot.advance.y += 64;
        slot.metrics.width += 128;
        slot.metrics.height += 64;
        slot.metrics.horiBearingX += 32;
        slot.metrics.horiBearingY += 64;
        slot.metrics.horiAdvance += 128;
        slot.metrics.vertBearingX += 32;
        slot.metrics.vertBearingY += 64;
        slot.metrics.vertAdvance += 128;
        slot.linearHoriAdvance += 5;
        slot.linearVertAdvance += 7;
        slot.bitmap_left += 3;
        slot.bitmap_top += 2;
        slot.lsb_delta += 9;
        slot.rsb_delta += 11;
    };
    edit(pair.guest.slot);
    edit(*pair.oracle->glyph);
}

static void MatchesEdited(const SlotPair& pair) {
    pair.Matches();
    const GuestGlyphSlotRec& actual = pair.guest.slot;
    const FT_GlyphSlot expected = pair.oracle->glyph;
    Require(actual.metrics.height == expected->metrics.height && actual.metrics.vertBearingX == expected->metrics.vertBearingX);
    Require(actual.metrics.vertBearingY == expected->metrics.vertBearingY);
    Require(actual.linearHoriAdvance == expected->linearHoriAdvance && actual.linearVertAdvance == expected->linearVertAdvance);
    Require(actual.bitmap_left == expected->bitmap_left && actual.bitmap_top == expected->bitmap_top);
    Require(actual.lsb_delta == expected->lsb_delta && actual.rsb_delta == expected->rsb_delta);
}

static void GuestSlotEditsSurvive(GuestLibrary& library, FT_Library nativeLibrary) {
    using Step = void (*)(SlotPair&);
    const Step render = [](SlotPair& pair) {
        Require(FT_Render_Glyph_nid_postfix(&pair.guest.slot, FT_RENDER_MODE_NORMAL) == FT_Render_Glyph(pair.oracle->glyph, FT_RENDER_MODE_NORMAL));
    };
    const Step embolden = [](SlotPair& pair) {
        FT_GlyphSlot_Embolden_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Embolden(pair.oracle->glyph);
    };
    const Step oblique = [](SlotPair& pair) {
        FT_GlyphSlot_Oblique_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Oblique(pair.oracle->glyph);
    };
    const Step own = [](SlotPair& pair) {
        Require(FT_GlyphSlot_Own_Bitmap_nid_postfix(&pair.guest.slot) == FT_GlyphSlot_Own_Bitmap(pair.oracle->glyph));
    };
    for (const Step step : {render, embolden, oblique, own}) {
        SlotPair outline(library, nativeLibrary, SquareGlyphFont('A', 700));
        EditSlots(outline);
        step(outline);
        MatchesEdited(outline);
        SlotPair bitmap(library, nativeLibrary, SquareGlyphFont('A', 700));
        render(bitmap);
        EditSlots(bitmap);
        step(bitmap);
        MatchesEdited(bitmap);
    }
    SlotPair replaced(library, nativeLibrary, SquareGlyphFont('A', 700));
    auto& outline = replaced.guest.slot.outline;
    std::vector points(outline.points, outline.points + outline.n_points);
    outline.points = points.data();
    EditSlots(replaced);
    own(replaced);
    Require(outline.points == points.data());
    MatchesEdited(replaced);
}

static void EmboldenBitmapGlyph(GuestLibrary& library, FT_Library nativeLibrary) {
    const std::vector<unsigned char> bytes = FontFixture::BitmapFont();
    GuestFace guest;
    guest.library = &library;
    FT_Face oracle = nullptr;
    Require(FT_New_Memory_Face(library.host, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &guest.host) == 0);
    Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0);
    SyncFace(guest);
    const std::uint32_t glyph = FT_Get_Char_Index(oracle, 65);
    Require(glyph != 0);
    Require(FT_Load_Glyph_nid_postfix(&guest.rec, glyph, FT_LOAD_DEFAULT) == FT_Load_Glyph(oracle, glyph, FT_LOAD_DEFAULT));
    Require(guest.host->glyph->format == FT_GLYPH_FORMAT_BITMAP);
    const FT_Bitmap before = oracle->glyph->bitmap;
    FT_GlyphSlot_Embolden_nid_postfix(&guest.slot);
    FT_GlyphSlot_Embolden(oracle->glyph);
    const GuestBitmap& actual = guest.slot.bitmap;
    const FT_Bitmap& expected = oracle->glyph->bitmap;
    Require(expected.width != before.width || expected.rows != before.rows);
    Require(actual.rows == expected.rows && actual.width == expected.width && actual.pitch == expected.pitch);
    Require(actual.pixel_mode == expected.pixel_mode && actual.buffer && expected.buffer);
    Require(std::memcmp(actual.buffer, expected.buffer, static_cast<std::size_t>(expected.pitch) * expected.rows) == 0);
    Require(guest.slot.bitmap_left == oracle->glyph->bitmap_left && guest.slot.bitmap_top == oracle->glyph->bitmap_top);
    Require(guest.slot.advance.x == oracle->glyph->advance.x && guest.slot.metrics.width == oracle->glyph->metrics.width);
    Require(FT_Done_Face(guest.host) == 0 && FT_Done_Face(oracle) == 0);
}

int main() {
    GuestLibrary library{};
    FT_Library nativeLibrary = nullptr;
    Require(FT_Init_FreeType(&library.host) == 0 && FT_Init_FreeType(&nativeLibrary) == 0);
    {
        SlotPair pair(library, nativeLibrary, SquareGlyphFont('A', 700));
        pair.Matches();
        const FT_Outline& outline = pair.oracle->glyph->outline;
        std::vector<FT_Vector> initial(outline.points, outline.points + outline.n_points);
        FT_GlyphSlot_Oblique_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Oblique(pair.oracle->glyph);
        pair.Matches();
        bool changed = false;
        for (std::size_t index = 0; index < initial.size(); ++index) changed |= initial[index].x != outline.points[index].x;
        Require(changed);
        pair.guest.slot.outline.points[1].y += 64;
        pair.oracle->glyph->outline.points[1].y += 64;
        FT_GlyphSlot_Oblique_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Oblique(pair.oracle->glyph);
        pair.Matches();
    }
    {
        SlotPair pair(library, nativeLibrary, SquareGlyphFont('A', 700));
        const FT_Outline& outline = pair.oracle->glyph->outline;
        std::vector<FT_Vector> initial(outline.points, outline.points + outline.n_points);
        FT_GlyphSlot_Embolden_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Embolden(pair.oracle->glyph);
        pair.Matches();
        bool changed = false;
        for (std::size_t index = 0; index < initial.size(); ++index) changed |= initial[index].x != outline.points[index].x || initial[index].y != outline.points[index].y;
        Require(changed);
        pair.guest.slot.outline.points[0].x += 32;
        pair.oracle->glyph->outline.points[0].x += 32;
        FT_GlyphSlot_Embolden_nid_postfix(&pair.guest.slot);
        FT_GlyphSlot_Embolden(pair.oracle->glyph);
        pair.Matches();
    }
    EmboldenBitmapGlyph(library, nativeLibrary);
    GuestSlotEditsSurvive(library, nativeLibrary);
    FT_GlyphSlot_Embolden_nid_postfix(nullptr);
    FT_GlyphSlot_Oblique_nid_postfix(nullptr);
    GuestGlyphSlotRec unregistered{};
    FT_GlyphSlot_Oblique_nid_postfix(&unregistered);
    FT_GlyphSlot_Embolden_nid_postfix(&unregistered);
    Require(FT_Done_FreeType(library.host) == 0 && FT_Done_FreeType(nativeLibrary) == 0);
}
