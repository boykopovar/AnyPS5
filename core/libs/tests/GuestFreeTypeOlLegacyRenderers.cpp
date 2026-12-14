#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "LegacyFreeTypeOlRendererExpected.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MODULE_H
#include FT_RENDER_H
#include FT_BITMAP_H
#include <freetype/ftoutln.h>
#include <freetype/internal/ftobjs.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

using FreeType::GuestLibrary;
using namespace LegacyFreeTypeOlRendererExpected;

static void Require(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "FreeTypeOl legacy renderer check failed at line %d\n", line);
        std::abort();
    }
}

#define REQUIRE(condition) Require((condition), __LINE__)

struct OutlineData {
    FT_Vector points[8];
    unsigned char tags[8];
    unsigned short contours[2];
    short pointCount;
    short contourCount;
};

static OutlineData Triangle() {
    OutlineData data{};
    data.points[0] = {0, 0};
    data.points[1] = {8 * 64, 0};
    data.points[2] = {4 * 64 + 32, 8 * 64};
    data.pointCount = 3;
    data.contours[0] = 2;
    data.contourCount = 1;
    for (int i = 0; i < 3; ++i) data.tags[i] = FT_CURVE_TAG_ON;
    return data;
}

static OutlineData Square() {
    OutlineData data{};
    data.points[0] = {64, 64};
    data.points[1] = {7 * 64, 64};
    data.points[2] = {7 * 64, 7 * 64};
    data.points[3] = {64, 7 * 64};
    data.pointCount = 4;
    data.contours[0] = 3;
    data.contourCount = 1;
    for (int i = 0; i < 4; ++i) data.tags[i] = FT_CURVE_TAG_ON;
    return data;
}

struct Libraries {
    GuestLibrary guest{};

    Libraries() { REQUIRE(FT_Init_FreeType(&guest.host) == 0); }
    ~Libraries() { REQUIRE(FT_Done_FreeType(guest.host) == 0); }
};

static FT_Renderer Renderer(FT_Library library, const char* name) {
    FT_Module module = FT_Get_Module(library, name);
    REQUIRE(module != nullptr);
    return reinterpret_cast<FT_Renderer>(module);
}

template <typename T>
static T Field(const void* record, std::size_t offset) {
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(record) + offset, sizeof(value));
    return value;
}

static void CheckBitmap(const unsigned char* actual, const unsigned char* expected, std::size_t bytes) {
    for (std::size_t index = 0; index < bytes; ++index) {
        if (actual[index] != expected[index]) {
            std::fprintf(stderr, "bitmap byte %zu: got %02x expected %02x\n", index, actual[index], expected[index]);
            std::abort();
        }
    }
}

static void RenderAndCheck(GuestLibrary& guest, const char* module, FT_Render_Mode mode, OutlineData data,
                           unsigned expectedWidth, unsigned expectedRows, unsigned expectedPitch,
                           unsigned expectedPixelMode, int expectedLeft, int expectedTop,
                           const unsigned char* expectedBytes) {
    FT_Renderer renderer = Renderer(guest.host, module);
    FT_GlyphSlotRec slot{};
    FT_GlyphSlot_InternalRec internal{};
    slot.internal = &internal;
    slot.library = guest.host;
    slot.format = FT_GLYPH_FORMAT_OUTLINE;
    slot.outline.n_points = data.pointCount;
    slot.outline.n_contours = data.contourCount;
    slot.outline.points = data.points;
    slot.outline.tags = data.tags;
    slot.outline.contours = data.contours;
    slot.outline.flags = 0;
    const FT_Error renderError = renderer->clazz->render_glyph(renderer, &slot, mode, nullptr);
    REQUIRE(renderError == 0);
    REQUIRE(slot.format == FT_GLYPH_FORMAT_BITMAP);
    REQUIRE(slot.bitmap.width == expectedWidth);
    REQUIRE(slot.bitmap.rows == expectedRows);
    REQUIRE(slot.bitmap.pitch == expectedPitch);
    REQUIRE(slot.bitmap.pixel_mode == expectedPixelMode);
    REQUIRE(slot.bitmap_left == expectedLeft);
    REQUIRE(slot.bitmap_top == expectedTop);
    REQUIRE(slot.bitmap.buffer != nullptr);
    CheckBitmap(slot.bitmap.buffer, expectedBytes, slot.bitmap.rows * slot.bitmap.pitch);
    REQUIRE(FT_Bitmap_Done(guest.host, &slot.bitmap) == 0);
}

static FT_GlyphSlotRec MakeSlot(FT_Library library, OutlineData& data, FT_GlyphSlot_InternalRec& internal) {
    FT_GlyphSlotRec slot{};
    slot.internal = &internal;
    slot.library = library;
    slot.format = FT_GLYPH_FORMAT_OUTLINE;
    slot.outline.n_points = data.pointCount;
    slot.outline.n_contours = data.contourCount;
    slot.outline.points = data.points;
    slot.outline.tags = data.tags;
    slot.outline.contours = data.contours;
    slot.outline.flags = 0;
    return slot;
}

static void TestFailurePaths() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const struct {
        const char* module;
        FT_Glyph_Format format;
        FT_Render_Mode mode;
        FT_Error expected;
    } cases[] = {
        {"smooth-lcd", FT_GLYPH_FORMAT_BITMAP, FT_RENDER_MODE_LCD, FT_Err_Invalid_Argument},
        {"smooth-lcdv", FT_GLYPH_FORMAT_BITMAP, FT_RENDER_MODE_LCD_V, FT_Err_Invalid_Argument},
        {"raster5", FT_GLYPH_FORMAT_BITMAP, FT_RENDER_MODE_NORMAL, FT_Err_Invalid_Argument},
        {"smooth-lcd", FT_GLYPH_FORMAT_OUTLINE, FT_RENDER_MODE_NORMAL, FT_Err_Cannot_Render_Glyph},
        {"smooth-lcdv", FT_GLYPH_FORMAT_OUTLINE, FT_RENDER_MODE_LCD, FT_Err_Cannot_Render_Glyph},
        {"raster5", FT_GLYPH_FORMAT_OUTLINE, FT_RENDER_MODE_MONO, FT_Err_Cannot_Render_Glyph},
    };
    for (const auto& entry : cases) {
        FT_Renderer renderer = Renderer(libraries.guest.host, entry.module);
        FT_GlyphSlot_InternalRec internal{};
        OutlineData triangle = Triangle();
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, triangle, internal);
        slot.format = entry.format;
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, entry.mode, nullptr) == entry.expected);
        REQUIRE(slot.bitmap.buffer == nullptr);
    }
}

static void TestTransformAndCBox() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "smooth-lcd");
    FT_GlyphSlot_InternalRec internal{};
    OutlineData triangle = Triangle();
    FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, triangle, internal);
    FT_BBox cbox{};
    renderer->clazz->get_glyph_cbox(renderer, &slot, &cbox);
    FT_BBox expected{};
    FT_Outline_Get_CBox(&slot.outline, &expected);
    REQUIRE(cbox.xMin == expected.xMin && cbox.yMin == expected.yMin && cbox.xMax == expected.xMax && cbox.yMax == expected.yMax);
    const FT_Matrix matrix{0x8000, 0, 0, 0x18000};
    const FT_Vector delta{10, -5};
    FT_Vector expectedPoints[8]{};
    std::memcpy(expectedPoints, triangle.points, sizeof(expectedPoints));
    FT_Outline expectedOutline = slot.outline;
    expectedOutline.points = expectedPoints;
    FT_Outline_Transform(&expectedOutline, &matrix);
    FT_Outline_Translate(&expectedOutline, delta.x, delta.y);
    REQUIRE(renderer->clazz->transform_glyph(renderer, &slot, &matrix, &delta) == 0);
    for (unsigned index = 0; index < static_cast<unsigned>(slot.outline.n_points); ++index) {
        REQUIRE(slot.outline.points[index].x == expectedOutline.points[index].x);
        REQUIRE(slot.outline.points[index].y == expectedOutline.points[index].y);
    }
}

static void TestLifecycle() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "smooth-lcd");
    FT_GlyphSlot_InternalRec internal{};
    OutlineData triangle = Triangle();
    FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, triangle, internal);
    REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_LCD, nullptr) == 0);
    REQUIRE(slot.bitmap.buffer != nullptr);
    REQUIRE(sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch(&libraries.guest) == 0);
    REQUIRE(FT_Get_Module(libraries.guest.host, "smooth-lcd") == nullptr);
    CheckBitmap(slot.bitmap.buffer, TriangleLcdBytes, slot.bitmap.rows * slot.bitmap.pitch);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    renderer = Renderer(libraries.guest.host, "smooth-lcd");
    OutlineData square = Square();
    FT_GlyphSlotRec second = MakeSlot(libraries.guest.host, square, internal);
    REQUIRE(renderer->clazz->render_glyph(renderer, &second, FT_RENDER_MODE_LCD, nullptr) == 0);
    CheckBitmap(second.bitmap.buffer, SquareLcdBytes, second.bitmap.rows * second.bitmap.pitch);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &second.bitmap) == 0);
}

using AddFn = void (APS5_VABI*)(void*);
using ExportFn = const void* (APS5_VABI*)();
using RemoveFn = int (APS5_VABI*)(void*);
using SupportFn = int (APS5_VABI*)(void*);

static void TestRecords() {
    const struct {
        const char* name;
        AddFn add;
        ExportFn exportModule;
        RemoveFn remove;
        SupportFn support;
    } entries[] = {
        {"smooth-lcd", sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch,
         sceFreeTypeOlFtaExportModuleSmoothLcd_nid_no_patch, sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch,
         sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch},
        {"smooth-lcdv", sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch,
         sceFreeTypeOlFtaExportModuleSmoothLcdv_nid_no_patch, sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch,
         sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch},
        {"raster5", sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch,
         sceFreeTypeOlFtaExportModuleRaster5_nid_no_patch, sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch,
         sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch},
    };
    for (const auto& entry : entries) {
        Libraries libraries;
        const void* record = entry.exportModule();
        REQUIRE(record != nullptr);
        REQUIRE(entry.exportModule() == record);
        REQUIRE((Field<std::uint64_t>(record, 0) & FT_MODULE_RENDERER) != 0);
        REQUIRE(Field<std::int64_t>(record, 8) == static_cast<std::int64_t>(sizeof(FT_RendererRec)));
        const auto* name = Field<const char*>(record, 16);
        REQUIRE(name != nullptr && std::strcmp(name, entry.name) == 0);
        REQUIRE(Field<std::int64_t>(record, 24) == 0x10000);
        REQUIRE(Field<std::int64_t>(record, 32) == 0x20000);
        REQUIRE(Field<std::uint32_t>(record, 72) == FT_GLYPH_FORMAT_OUTLINE);
        REQUIRE(Field<const void*>(record, 80) != nullptr);
        REQUIRE(Field<const void*>(record, 112) == nullptr);
        REQUIRE(sceFreeTypeOlAddModule_nid_postfix(&libraries.guest, record) == FT_Err_Ok);
        REQUIRE(FT_Get_Module(libraries.guest.host, entry.name) != nullptr);
        REQUIRE(sceFreeTypeOlFtaAddModule_nid_postfix(&libraries.guest, record) == FT_Err_Lower_Module_Version);
        REQUIRE(entry.support(&libraries.guest) == 0);
        REQUIRE(entry.remove(&libraries.guest) == 0);
        REQUIRE(FT_Get_Module(libraries.guest.host, entry.name) == nullptr);
        entry.add(&libraries.guest);
        REQUIRE(FT_Get_Module(libraries.guest.host, entry.name) != nullptr);
        REQUIRE(entry.remove(&libraries.guest) == 0);
        REQUIRE(entry.remove(&libraries.guest) == 0);
        Libraries generic;
        REQUIRE(sceFreeTypeOlFtaAddModule_nid_postfix(&generic.guest, record) == FT_Err_Ok);
        REQUIRE(FT_Get_Module(generic.guest.host, entry.name) != nullptr);
        REQUIRE(entry.remove(&generic.guest) == 0);
        REQUIRE(FT_Get_Module(generic.guest.host, entry.name) == nullptr);
    }
}

static void TestNullArguments() {
    Libraries libraries;
    auto* invalid = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10));
    alignas(GuestLibrary) unsigned char rawLibrary[sizeof(GuestLibrary) + alignof(GuestLibrary)]{};
    void* misaligned = rawLibrary + 1;
    for (const auto support : {sceFreeTypeOlFtaSupportRendererSmoothLcd_nid_no_patch,
                               sceFreeTypeOlFtaSupportRendererSmoothLcdv_nid_no_patch,
                               sceFreeTypeOlFtaSupportRendererRaster5_nid_no_patch}) {
        REQUIRE(support(nullptr) == 0x21);
        REQUIRE(support(invalid) == 0x21);
        REQUIRE(support(misaligned) == 0x21);
    }
    GuestLibrary empty{};
    for (const auto remove : {sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch,
                              sceFreeTypeOlFtaRemoveModuleSmoothLcdv_nid_no_patch,
                              sceFreeTypeOlFtaRemoveModuleRaster5_nid_no_patch}) {
        REQUIRE(remove(nullptr) == 0x21);
        REQUIRE(remove(&empty) == 0x21);
    }
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(nullptr);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(nullptr);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(nullptr);
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(invalid);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(invalid);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(invalid);
    REQUIRE(FT_Get_Module(libraries.guest.host, "smooth-lcd") == nullptr);
    REQUIRE(FT_Get_Module(libraries.guest.host, "smooth-lcdv") == nullptr);
    REQUIRE(FT_Get_Module(libraries.guest.host, "raster5") == nullptr);
}

static void TestRendering() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    RenderAndCheck(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, Triangle(), TriangleLcdWidth,
                   TriangleLcdRows, TriangleLcdPitch, TriangleLcdPixelMode, TriangleLcdLeft, TriangleLcdTop,
                   TriangleLcdBytes);
    RenderAndCheck(libraries.guest, "smooth-lcdv", FT_RENDER_MODE_LCD_V, Triangle(), TriangleLcdVWidth,
                   TriangleLcdVRows, TriangleLcdVPitch, TriangleLcdVPixelMode, TriangleLcdVLeft, TriangleLcdVTop,
                   TriangleLcdVBytes);
    RenderAndCheck(libraries.guest, "raster5", FT_RENDER_MODE_NORMAL, Triangle(), TriangleRaster5Width,
                   TriangleRaster5Rows, TriangleRaster5Pitch, TriangleRaster5PixelMode, TriangleRaster5Left,
                   TriangleRaster5Top, TriangleRaster5Bytes);
    RenderAndCheck(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, Square(), SquareLcdWidth, SquareLcdRows,
                   SquareLcdPitch, SquareLcdPixelMode, SquareLcdLeft, SquareLcdTop, SquareLcdBytes);
    RenderAndCheck(libraries.guest, "smooth-lcdv", FT_RENDER_MODE_LCD_V, Square(), SquareLcdVWidth, SquareLcdVRows,
                   SquareLcdVPitch, SquareLcdVPixelMode, SquareLcdVLeft, SquareLcdVTop, SquareLcdVBytes);
    RenderAndCheck(libraries.guest, "raster5", FT_RENDER_MODE_NORMAL, Square(), SquareRaster5Width,
                   SquareRaster5Rows, SquareRaster5Pitch, SquareRaster5PixelMode, SquareRaster5Left,
                   SquareRaster5Top, SquareRaster5Bytes);
}

static void TestEmptyOutline() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const struct {
        const char* module;
        FT_Render_Mode mode;
        unsigned pixelMode;
    } cases[] = {
        {"smooth-lcd", FT_RENDER_MODE_LCD, FT_PIXEL_MODE_LCD},
        {"smooth-lcdv", FT_RENDER_MODE_LCD_V, FT_PIXEL_MODE_LCD_V},
        {"raster5", FT_RENDER_MODE_NORMAL, FT_PIXEL_MODE_GRAY},
    };
    for (const auto& entry : cases) {
        FT_Renderer renderer = Renderer(libraries.guest.host, entry.module);
        OutlineData empty{};
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, empty, internal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, entry.mode, nullptr) == 0);
        REQUIRE(slot.bitmap.width == 0);
        REQUIRE(slot.bitmap.rows == 0);
        REQUIRE(slot.bitmap.pitch == 0);
        REQUIRE(slot.bitmap.pixel_mode == entry.pixelMode);
        REQUIRE(slot.bitmap_left == 0);
        REQUIRE(slot.bitmap_top == 0);
        if (slot.bitmap.buffer) REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
}

static void TestGuestSelection() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const char* names[] = {"smooth-lcd", "smooth-lcdv", "raster5"};
    for (const char* name : names) {
        FT_Renderer native = Renderer(libraries.guest.host, name);
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, name);
        REQUIRE(module == native);
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
        REQUIRE(FT_Get_Module_nid_postfix(&libraries.guest, name) == native);
    }
}

int main() {
    TestRecords();
    TestNullArguments();
    TestGuestSelection();
    TestRendering();
    TestFailurePaths();
    TestTransformAndCBox();
    TestLifecycle();
    TestEmptyOutline();
    return 0;
}
