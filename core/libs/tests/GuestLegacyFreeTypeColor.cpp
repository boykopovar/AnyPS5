#include "prx/libfreetype/libfreetype.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <sys/mman.h>
#include <unistd.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_COLOR_H
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {

constexpr std::array<std::uint8_t, 588> ColorFont{
    0x00, 0x01, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x80, 0x00, 0x03, 0x00, 0x20, 0x43, 0x4f, 0x4c, 0x52,
    0x00, 0x07, 0x00, 0x27, 0x00, 0x00, 0x01, 0xf4, 0x00, 0x00, 0x00, 0x1c, 0x43, 0x50, 0x41, 0x4c,
    0x02, 0x85, 0x04, 0x40, 0x00, 0x00, 0x02, 0x10, 0x00, 0x00, 0x00, 0x3c, 0x63, 0x6d, 0x61, 0x70,
    0x00, 0x0c, 0x00, 0x94, 0x00, 0x00, 0x01, 0x34, 0x00, 0x00, 0x00, 0x34, 0x67, 0x6c, 0x79, 0x66,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x74, 0x00, 0x00, 0x00, 0x01, 0x68, 0x65, 0x61, 0x64,
    0x2d, 0x35, 0x60, 0xca, 0x00, 0x00, 0x00, 0xac, 0x00, 0x00, 0x00, 0x36, 0x68, 0x68, 0x65, 0x61,
    0x03, 0x22, 0x01, 0x2e, 0x00, 0x00, 0x00, 0xe4, 0x00, 0x00, 0x00, 0x24, 0x68, 0x6d, 0x74, 0x78,
    0x01, 0xf4, 0x00, 0x00, 0x00, 0x00, 0x01, 0x28, 0x00, 0x00, 0x00, 0x0a, 0x6c, 0x6f, 0x63, 0x61,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x68, 0x00, 0x00, 0x00, 0x0a, 0x6d, 0x61, 0x78, 0x70,
    0x00, 0x05, 0x00, 0x02, 0x00, 0x00, 0x01, 0x08, 0x00, 0x00, 0x00, 0x20, 0x6e, 0x61, 0x6d, 0x65,
    0x06, 0x1c, 0x5c, 0xce, 0x00, 0x00, 0x01, 0x78, 0x00, 0x00, 0x00, 0x7c, 0x00, 0x01, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x68, 0xb2, 0x2b, 0xca, 0x5f, 0x0f, 0x3c, 0xf5, 0x00, 0x03, 0x03, 0xe8,
    0x00, 0x00, 0x00, 0x00, 0xe7, 0x0f, 0x8f, 0xf5, 0x00, 0x00, 0x00, 0x00, 0xe7, 0x0f, 0x8f, 0xf5,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x02, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x03, 0x20, 0xff, 0x38, 0x00, 0x00, 0x01, 0xf4,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xf4, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x14,
    0x00, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x14, 0x00, 0x04, 0x00, 0x20, 0x00, 0x00, 0x00, 0x04,
    0x00, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x41, 0xff, 0xff, 0x00, 0x00, 0x00, 0x41, 0xff, 0xff,
    0xff, 0xc0, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x66, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x02, 0x00, 0x01, 0x00, 0x01, 0x00, 0x03, 0x00, 0x01, 0x04, 0x09, 0x00, 0x01, 0x00, 0x02,
    0x00, 0x02, 0x00, 0x03, 0x00, 0x01, 0x04, 0x09, 0x00, 0x02, 0x00, 0x02, 0x00, 0x04, 0x00, 0x03,
    0x00, 0x01, 0x04, 0x09, 0x01, 0x00, 0x00, 0x04, 0x00, 0x06, 0x00, 0x03, 0x00, 0x01, 0x04, 0x09,
    0x01, 0x01, 0x00, 0x04, 0x00, 0x0a, 0x00, 0x03, 0x00, 0x01, 0x04, 0x09, 0x01, 0x02, 0x00, 0x04,
    0x00, 0x0e, 0x00, 0x03, 0x00, 0x01, 0x04, 0x09, 0x01, 0x03, 0x00, 0x04, 0x00, 0x12, 0x43, 0x52,
    0x00, 0x43, 0x00, 0x52, 0x00, 0x50, 0x00, 0x30, 0x00, 0x50, 0x00, 0x31, 0x00, 0x45, 0x00, 0x30,
    0x00, 0x45, 0x00, 0x31, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x00, 0x14,
    0x00, 0x02, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x01,
    0x00, 0x01, 0x00, 0x02, 0x00, 0x02, 0x00, 0x04, 0x00, 0x00, 0x00, 0x1c, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x34, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0xff, 0xff,
    0xff, 0x80, 0x00, 0xff, 0x00, 0xff, 0x00, 0x80, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x02, 0x01, 0x00, 0x01, 0x01, 0x01, 0x02, 0x01, 0x03};

void Require(bool value) {
    if (!value) std::abort();
}

void CheckLayers(FreeType::GuestFaceRec* guest, FT_Face native, std::uint32_t baseGlyph) {
    LegacyFreeType::GuestLayerIterator guestIterator{};
    FT_LayerIterator nativeIterator{};
    for (int step = 0; step < 4; ++step) {
        std::uint32_t guestGlyph = 0xffff;
        std::uint32_t guestColor = 0xffff;
        FT_UInt nativeGlyph = 0xffff;
        FT_UInt nativeColor = 0xffff;
        const auto found = FT_Get_Color_Glyph_Layer_nid_postfix(guest, baseGlyph, &guestGlyph, &guestColor, &guestIterator);
        Require(found == FT_Get_Color_Glyph_Layer(native, baseGlyph, &nativeGlyph, &nativeColor, &nativeIterator));
        Require(guestGlyph == nativeGlyph && guestColor == nativeColor);
        Require(guestIterator.num_layers == nativeIterator.num_layers && guestIterator.layer == nativeIterator.layer);
        Require((guestIterator.p == nullptr) == (nativeIterator.p == nullptr));
    }
}

std::uintptr_t g_glyphAddr = 0;
std::uintptr_t g_colorAddr = 0;
std::uintptr_t g_iterAddr = 0;
std::size_t g_glyphHits = 0;
std::size_t g_colorHits = 0;
std::size_t g_iterHits = 0;

void ColorHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_glyphAddr && bytes == sizeof(std::uint32_t)) ++g_glyphHits;
    if (address == g_colorAddr && bytes == sizeof(std::uint32_t)) ++g_colorHits;
    if (address == g_iterAddr && bytes == sizeof(LegacyFreeType::GuestLayerIterator)) ++g_iterHits;
    errno = EIO;
}

}

int main() {
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FT_Library nativeLibrary = nullptr;
    Require(FT_Init_FreeType_nid_postfix(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0);
    FreeType::GuestFaceRec* guest = nullptr;
    FT_Face native = nullptr;
    Require(FT_New_Memory_Face_nid_postfix(guestLibrary, ColorFont.data(), static_cast<std::int64_t>(ColorFont.size()), 0, &guest) == 0);
    Require(FT_New_Memory_Face(nativeLibrary, ColorFont.data(), static_cast<FT_Long>(ColorFont.size()), 0, &native) == 0);

    LegacyFreeType::GuestPaletteData data{};
    FT_Palette_Data nativeData{};
    Require(FT_Palette_Data_Get_nid_postfix(guest, &data) == 0 && FT_Palette_Data_Get(native, &nativeData) == 0);
    Require(data.num_palettes == 2 && data.num_palettes == nativeData.num_palettes && data.num_palette_entries == nativeData.num_palette_entries);
    for (std::uint16_t index = 0; index < 2; ++index) {
        Require(data.palette_name_ids[index] == nativeData.palette_name_ids[index] && data.palette_flags[index] == nativeData.palette_flags[index]);
        Require(data.palette_entry_name_ids[index] == nativeData.palette_entry_name_ids[index]);
    }
    Require(FT_Palette_Data_Get_nid_postfix(guest, nullptr) == FT_Err_Invalid_Argument);
    Require(FT_Palette_Data_Get_nid_postfix(nullptr, &data) == FT_Err_Invalid_Face_Handle);

    for (std::uint16_t index = 0; index < 3; ++index) {
        LegacyFreeType::GuestColor* palette = nullptr;
        FT_Color* nativePalette = nullptr;
        const auto error = FT_Palette_Select_nid_postfix(guest, index, &palette);
        Require(error == FT_Palette_Select(native, index, &nativePalette));
        if (error == 0) Require(palette && std::memcmp(palette, nativePalette, 2 * sizeof(FT_Color)) == 0);
        Require(FT_Palette_Select_nid_postfix(guest, index, nullptr) == error);
    }
    LegacyFreeType::GuestColor* palette = nullptr;
    Require(FT_Palette_Select_nid_postfix(guest, 0, &palette) == 0);
    Require(palette[0].red == 0xff && palette[0].green == 0 && palette[0].blue == 0 && palette[0].alpha == 0xff);
    Require(FT_Palette_Select_nid_postfix(nullptr, 0, &palette) == FT_Err_Invalid_Face_Handle);
    errno = 71;
    Require(FT_Palette_Data_Get_nid_postfix(guest, reinterpret_cast<LegacyFreeType::GuestPaletteData*>(0x10)) == FT_Err_Invalid_Argument);
    Require(FT_Palette_Select_nid_postfix(guest, 0, reinterpret_cast<LegacyFreeType::GuestColor**>(0x10)) == FT_Err_Invalid_Argument);
    Require(errno == 71);

    for (const std::uint32_t baseGlyph : {0u, 1u, 2u, 4u}) CheckLayers(guest, native, baseGlyph);
    LegacyFreeType::GuestLayerIterator iterator{};
    std::uint32_t glyph = 0;
    std::uint32_t color = 0;
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, &color, &iterator) == 1 && glyph == 2 && color == 0 && iterator.num_layers == 2);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, &color, &iterator) == 1 && glyph == 3 && color == 1);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, &color, &iterator) == 0);
    iterator = {};
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, &color, nullptr) == 0);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, nullptr, &color, &iterator) == 0 && !iterator.p);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(nullptr, 1, &glyph, &color, &iterator) == 0);
    errno = 71;
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, reinterpret_cast<std::uint32_t*>(0x10), &color, &iterator) == 0);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, reinterpret_cast<std::uint32_t*>(0x10), &iterator) == 0);
    Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &glyph, &color, reinterpret_cast<LegacyFreeType::GuestLayerIterator*>(0x10)) == 0);
    Require(errno == 71);

    {
#ifdef _WIN32
        const std::size_t pageSize = 4096;
        void* mapping = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(mapping != nullptr);
#else
        const long configuredPageSize = sysconf(_SC_PAGESIZE);
        const std::size_t pageSize = static_cast<std::size_t>(configuredPageSize > 0 ? configuredPageSize : 4096);
        void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
#endif
        auto* base = static_cast<char*>(mapping);
        auto* mappedGlyph = reinterpret_cast<std::uint32_t*>(base);
        auto* mappedColor = reinterpret_cast<std::uint32_t*>(base + 64);
        auto* mappedIterator = reinterpret_cast<LegacyFreeType::GuestLayerIterator*>(base + 128);
        *mappedGlyph = 0;
        *mappedColor = 0;
        *mappedIterator = {};
        g_glyphAddr = reinterpret_cast<std::uintptr_t>(mappedGlyph);
        g_colorAddr = reinterpret_cast<std::uintptr_t>(mappedColor);
        g_iterAddr = reinterpret_cast<std::uintptr_t>(mappedIterator);
        g_glyphHits = 0;
        g_colorHits = 0;
        g_iterHits = 0;
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ColorHostWriteHook);
        errno = 71;
        Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, mappedGlyph, mappedColor, nullptr) == 0);
        Require(errno == 71);
        Require(g_glyphHits == 1 && g_colorHits == 1);
        g_glyphHits = 0;
        g_colorHits = 0;
        g_iterHits = 0;
        errno = 71;
        Require(FT_Get_Color_Glyph_Layer_nid_postfix(nullptr, 1, mappedGlyph, mappedColor, mappedIterator) == 0);
        Require(errno == 71);
        Require(g_glyphHits == 1 && g_colorHits == 1 && g_iterHits == 2);
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#ifndef _WIN32
        if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapping, pageSize);
            if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize)) {
                const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
                *mappedGlyph = 0;
                *mappedColor = 0;
                *mappedIterator = {};
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(mapping), pageSize, ignore, nullptr);
                Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, mappedGlyph, mappedColor, mappedIterator) == 1);
                Require(*mappedGlyph == 2 && *mappedColor == 0 && mappedIterator->num_layers == 2);
            }
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapping, pageSize);
        }
        munmap(mapping, pageSize);
#else
        VirtualFree(mapping, 0, MEM_RELEASE);
#endif
    }

    Require(FT_Done_Face_nid_postfix(guest) == 0 && FT_Done_Face(native) == 0);

    constexpr std::size_t secondLayer = 524;
    for (const auto [glyphId, paletteIndex] : {std::pair<std::uint8_t, std::uint8_t>{4, 1}, {3, 2}}) {
        auto invalid = ColorFont;
        invalid[secondLayer + 1] = glyphId;
        invalid[secondLayer + 3] = paletteIndex;
        Require(FT_New_Memory_Face_nid_postfix(guestLibrary, invalid.data(), static_cast<std::int64_t>(invalid.size()), 0, &guest) == 0);
        Require(FT_New_Memory_Face(nativeLibrary, invalid.data(), static_cast<FT_Long>(invalid.size()), 0, &native) == 0);
        CheckLayers(guest, native, 1);
        LegacyFreeType::GuestLayerIterator layers{};
        std::uint32_t layerGlyph = 0x1234;
        std::uint32_t layerColor = 0x5678;
        Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &layerGlyph, &layerColor, &layers) == 1);
        Require(FT_Get_Color_Glyph_Layer_nid_postfix(guest, 1, &layerGlyph, &layerColor, &layers) == 0);
        Require(layerGlyph == glyphId && layerColor == paletteIndex && layers.layer == 1);
        Require(FT_Done_Face_nid_postfix(guest) == 0 && FT_Done_Face(native) == 0);
    }

    Require(FT_Done_FreeType_nid_postfix(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0);
    return 0;
}
