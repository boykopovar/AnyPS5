#include "FreeTypeFontFixture.hpp"
#include "FontFixture.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>

namespace {

using FreeType::GuestFaceRec;
using FreeType::GuestGlyphSlotRec;
using FreeType::GuestLibrary;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libSceFreeTypeOt render internal: %s\n", message);
    std::exit(1);
}

template<typename TCall>
bool Throws(TCall call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

struct Face {
    GuestFaceRec* guest = nullptr;
    FT_Face oracle = nullptr;
};

Face Open(GuestLibrary* library, FT_Library native, const std::vector<unsigned char>& bytes) {
    Face face;
    Require(FT_New_Memory_Face_nid_postfix(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face.guest) == 0 && face.guest, "open guest face");
    Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &face.oracle) == 0, "open oracle face");
    Require(FT_Set_Pixel_Sizes_nid_postfix(face.guest, 24, 24) == 0 && FT_Set_Pixel_Sizes(face.oracle, 24, 24) == 0, "pixel sizes");
    Require(FT_Load_Glyph_nid_postfix(face.guest, 1, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(face.oracle, 1, FT_LOAD_DEFAULT) == 0, "load glyph");
    Require(face.guest->glyph && face.oracle->glyph->format == FT_GLYPH_FORMAT_OUTLINE, "outline glyph");
    return face;
}

void Close(Face& face) {
    Require(FT_Done_Face_nid_postfix(face.guest) == 0 && FT_Done_Face(face.oracle) == 0, "release faces");
}

void CheckBitmapOwnership(GuestLibrary* library, GuestLibrary* other, FT_Library native) {
    const auto bytes = FontFixture::BitmapFont();
    Face face;
    Require(FT_New_Memory_Face_nid_postfix(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face.guest) == 0 &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &face.oracle) == 0,
            "open bitmap faces");
    const auto glyph = FT_Get_Char_Index(face.oracle, 'A');
    Require(glyph && FT_Load_Glyph_nid_postfix(face.guest, glyph, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(face.oracle, glyph, FT_LOAD_DEFAULT) == 0,
            "load a borrowed bitmap");
    auto* slot = face.guest->glyph;
    Require(slot && slot->format == FT_GLYPH_FORMAT_BITMAP && slot->bitmap.buffer && slot->bitmap.rows == 1 && slot->bitmap.pitch == 1,
            "the bitmap fixture supplies one row");
    const auto* borrowed = slot->bitmap.buffer;
    const auto* owner = static_cast<const FreeType::GuestFace*>(slot->internal);
    Require(owner && owner->host->glyph->bitmap.buffer == borrowed, "the published slot points at the host bitmap");

    GuestGlyphSlotRec copy = *slot;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(&copy); }), "a copied slot cannot claim a registered library");
    slot->library = other;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot); }), "a foreign library cannot own this slot");
    FreeType::GuestSlotInternalRec raw{};
    raw.flags = FreeType::GlyphOwnBitmap;
    slot->internal = &raw;
    slot->library = library;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot); }), "the internal pointer must identify the face");
    FreeType::GuestBitmapLibrary standalone{};
    slot->library = &standalone;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot); }), "a registered slot cannot switch to raw records");
    *slot = copy;
    slot->face = nullptr;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot); }), "a registered slot must reference its face");
    *slot = copy;
    ++slot->bitmap.width;
    Require(Throws([&] { sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot); }), "the bitmap must match its host");
    *slot = copy;
    Require(owner->host->glyph->bitmap.buffer == borrowed, "rejected calls leave the host bitmap borrowed");

    slot->advance.x = 321;
    Require(sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot) == 0 && FT_GlyphSlot_Own_Bitmap(face.oracle->glyph) == 0, "own the borrowed bitmap");
    Require(slot->advance.x == 321, "owning a bitmap preserves a guest advance");
    const auto* owned = slot->bitmap.buffer;
    Require(owned && owned != borrowed && owned == owner->host->glyph->bitmap.buffer, "the guest and host share the owned copy");
    Require(slot->bitmap.rows == face.oracle->glyph->bitmap.rows && slot->bitmap.pitch == face.oracle->glyph->bitmap.pitch &&
                slot->bitmap.width == face.oracle->glyph->bitmap.width && owned[0] == face.oracle->glyph->bitmap.buffer[0],
            "owned geometry and pixels match FreeType");
    errno = 71;
    Require(sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot) == 0 && errno == 71, "checking an owned bitmap preserves errno");
    Require(slot->bitmap.buffer == owned && slot->advance.x == 321, "a second ownership call preserves the buffer and guest advance");
    Require(FT_GlyphSlot_Own_Bitmap_nid_postfix(slot) == 0 && slot->bitmap.buffer == owned, "both providers see the same ownership flag");
    Require(slot->internal == owner && slot->face == face.guest && slot->library == library && face.guest->face_index == 0, "ownership preserves the face");
    Require(FT_Load_Glyph_nid_postfix(face.guest, glyph, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(face.oracle, glyph, FT_LOAD_DEFAULT) == 0,
            "reload the bitmap glyph");
    const auto* reloaded = slot->bitmap.buffer;
    Require(reloaded && reloaded == borrowed && reloaded == owner->host->glyph->bitmap.buffer, "reload borrows the font pixels again");
    Require(sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot) == 0 && FT_GlyphSlot_Own_Bitmap(face.oracle->glyph) == 0, "own the reloaded bitmap");
    Require(slot->bitmap.buffer && slot->bitmap.buffer != reloaded && slot->bitmap.buffer == owner->host->glyph->bitmap.buffer &&
                slot->bitmap.buffer[0] == face.oracle->glyph->bitmap.buffer[0],
            "the reloaded bitmap gets its own copy");
    Close(face);
}

}

int main() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    GuestLibrary* library = nullptr;
    GuestLibrary* other = nullptr;
    FT_Library native = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&library) == 0 && FT_Init_FreeType_nid_postfix(&other) == 0 && FT_Init_FreeType(&native) == 0, "initialize");
    CheckBitmapOwnership(library, other, native);
    for (const std::int32_t mode : {FT_RENDER_MODE_NORMAL, FT_RENDER_MODE_MONO}) {
        Face face = Open(library, native, bytes);
        GuestGlyphSlotRec* slot = face.guest->glyph;
        Require(FT_Render_Glyph_Internal_nid_postfix(library, slot, mode) == FT_Render_Glyph(face.oracle->glyph, static_cast<FT_Render_Mode>(mode)), "render result");
        const FT_Bitmap& expected = face.oracle->glyph->bitmap;
        Require(slot->format == static_cast<std::uint32_t>(face.oracle->glyph->format), "rendered format");
        Require(slot->bitmap.rows == expected.rows && slot->bitmap.width == expected.width && slot->bitmap.pitch == expected.pitch, "bitmap size");
        Require(slot->bitmap_left == face.oracle->glyph->bitmap_left && slot->bitmap_top == face.oracle->glyph->bitmap_top, "bitmap origin");
        Require(expected.rows > 0 && expected.buffer && slot->bitmap.buffer, "bitmap pixels");
        const auto pitch = static_cast<std::size_t>(expected.pitch < 0 ? -expected.pitch : expected.pitch);
        Require(std::memcmp(slot->bitmap.buffer, expected.buffer, pitch * expected.rows) == 0, "bitmap bytes");
        const auto* rendered = slot->bitmap.buffer;
        Require(sceFreeTypeOtGlyphSlotOwnBitmap_nid_no_patch(slot) == 0 && slot->bitmap.buffer == rendered, "a rendered bitmap is already owned");
        Require(FT_Render_Glyph_Internal_nid_postfix(library, slot, mode) == FT_Render_Glyph(face.oracle->glyph, static_cast<FT_Render_Mode>(mode)), "render bitmap again");
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(other, slot, mode); }), "foreign library throws");
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(nullptr, slot, mode); }), "null library throws");
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(library, nullptr, mode); }), "null slot throws");
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(reinterpret_cast<GuestLibrary*>(0x10), slot, mode); }), "bad library throws");
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(library, reinterpret_cast<GuestGlyphSlotRec*>(0x10), mode); }), "bad slot throws");
        GuestLibrary fakeLibrary{};
        fakeLibrary.host = library->host;
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(&fakeLibrary, slot, mode); }), "unregistered library throws");
        GuestGlyphSlotRec copy = *slot;
        Require(Throws([&] { FT_Render_Glyph_Internal_nid_postfix(library, &copy, mode); }), "unregistered slot throws");
        Close(face);
    }
    Require(FT_Done_FreeType_nid_postfix(other) == 0 && FT_Done_FreeType_nid_postfix(library) == 0 && FT_Done_FreeType(native) == 0, "release libraries");
    std::puts("libSceFreeTypeOt: FT_Render_Glyph_Internal matches FreeType");
    return 0;
}
