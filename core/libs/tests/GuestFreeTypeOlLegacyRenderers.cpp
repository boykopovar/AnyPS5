#include "prx/libSceFreeTypeOl/libSceFreeTypeOl.hpp"
#include "prx/libSceFreeTypeOl/LegacySpan.hpp"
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
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <vector>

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

struct GuardMemory {
    static constexpr std::size_t Prefix = 64;
    static constexpr std::size_t Suffix = 4096;
    static constexpr std::uint64_t Magic = 0x4c45474143594755ull;

    struct Header {
        std::size_t size;
        std::uint64_t magic;
    };
    static_assert(sizeof(Header) <= Prefix);

    long broken = 0;
    std::size_t liveAllocs = 0;
    std::size_t allocCount = 0;
    long failSize = 0;
    bool failOnce = false;
    void (*reenter)(void*) = nullptr;
    void* reenterContext = nullptr;
    bool reentered = false;
    bool reenterAfterAdd = false;

    static void Check(GuardMemory& state, void* pointer, const char* what) {
        if (!pointer) return;
        auto* block = static_cast<unsigned char*>(pointer) - Prefix;
        Header header{};
        std::memcpy(&header, block, sizeof(header));
        if (header.magic != Magic) {
            std::fprintf(stderr, "guard: bad header on %s\n", what);
            ++state.broken;
            return;
        }
        for (std::size_t index = sizeof(Header); index < Prefix; ++index) {
            if (block[index] != 0xAB) {
                std::fprintf(stderr, "guard: underrun on %s at -%zu\n", what, Prefix - index);
                ++state.broken;
                break;
            }
        }
        const unsigned char* suffix = block + Prefix + header.size;
        for (std::size_t index = 0; index < Suffix; ++index) {
            if (suffix[index] != 0xCD) {
                std::fprintf(stderr, "guard: overrun on %s at +%zu\n", what, index + 1);
                ++state.broken;
                break;
            }
        }
    }

    static void* Alloc(FT_Memory memory, long size) {
        auto* state = static_cast<GuardMemory*>(memory->user);
        if (state->reenter && !state->reentered && size == 16384 && state->reenterAfterAdd) {
            state->reentered = true;
            state->reenter(state->reenterContext);
        }
        if (state->failSize && size == state->failSize) {
            if (state->failOnce) state->failSize = 0;
            return nullptr;
        }
        const std::size_t bytes = size > 0 ? static_cast<std::size_t>(size) : 1;
        auto* block = static_cast<unsigned char*>(std::malloc(Prefix + bytes + Suffix));
        if (!block) return nullptr;
        Header header{bytes, Magic};
        std::memcpy(block, &header, sizeof(header));
        std::memset(block + sizeof(header), 0xAB, Prefix - sizeof(header));
        std::memset(block + Prefix + bytes, 0xCD, Suffix);
        ++state->liveAllocs;
        ++state->allocCount;
        return block + Prefix;
    }

    static void Free(FT_Memory memory, void* pointer) {
        if (!pointer) return;
        auto* state = static_cast<GuardMemory*>(memory->user);
        Check(*state, pointer, "free");
        REQUIRE(state->liveAllocs > 0);
        --state->liveAllocs;
        std::free(static_cast<unsigned char*>(pointer) - Prefix);
    }

    static void* Realloc(FT_Memory memory, long current, long size, void* pointer) {
        auto* state = static_cast<GuardMemory*>(memory->user);
        if (state->failSize && size == state->failSize) {
            if (state->failOnce) state->failSize = 0;
            return nullptr;
        }
        void* replacement = Alloc(memory, size);
        if (!replacement) return nullptr;
        if (pointer) {
            const std::size_t copy = static_cast<std::size_t>(current < size ? current : size);
            std::memcpy(replacement, pointer, copy);
            Free(memory, pointer);
        }
        return replacement;
    }
};

struct GuardedLibraries {
    GuardMemory memory;
    GuestLibrary guest{};
    FT_MemoryRec_ memoryRec{&memory, GuardMemory::Alloc, GuardMemory::Free, GuardMemory::Realloc};

    GuardedLibraries() {
        REQUIRE(FT_New_Library(&memoryRec, &guest.host) == 0);
        FT_Add_Default_Modules(guest.host);
    }
    ~GuardedLibraries() {
        REQUIRE(FT_Done_Library(guest.host) == 0);
        REQUIRE(memory.broken == 0);
        REQUIRE(memory.liveAllocs == 0);
    }
};

struct FakeFace {
    FT_DriverRec driver{};
    FT_FaceRec face{};
    FT_SizeRec size{};

    FakeFace(FT_Library library, FT_GlyphSlot slot) {
        driver.root.library = library;
        face.driver = &driver;
        face.glyph = slot;
        face.size = &size;
        size.metrics.x_ppem = 0x7FFF;
        size.metrics.y_ppem = 0x7FFF;
        slot->face = &face;
    }
};

struct LargeOutline {
    std::vector<FT_Vector> points;
    std::vector<unsigned char> tags;
    std::vector<unsigned short> contours;
    unsigned flags = 0;
};

static LargeOutline MakeOutline(const std::int32_t* xy, std::size_t pointCount, const unsigned char* tags,
                                const unsigned short* contours, std::size_t contourCount, unsigned flags) {
    LargeOutline data;
    data.points.resize(pointCount);
    for (std::size_t index = 0; index < pointCount; ++index)
        data.points[index] = FT_Vector{xy[2 * index], xy[2 * index + 1]};
    data.tags.assign(tags, tags + pointCount);
    data.contours.resize(contourCount);
    for (std::size_t index = 0; index < contourCount; ++index)
        data.contours[index] = contours[index];
    data.flags = flags;
    return data;
}

static FT_GlyphSlotRec MakeSlot(FT_Library library, LargeOutline& data, FT_GlyphSlot_InternalRec& internal) {
    FT_GlyphSlotRec slot{};
    slot.internal = &internal;
    slot.library = library;
    slot.format = FT_GLYPH_FORMAT_OUTLINE;
    slot.outline.n_points = static_cast<short>(data.points.size());
    slot.outline.n_contours = static_cast<short>(data.contours.size());
    slot.outline.points = data.points.data();
    slot.outline.tags = data.tags.data();
    slot.outline.contours = data.contours.data();
    slot.outline.flags = static_cast<short>(data.flags);
    return slot;
}

static std::uint64_t BitmapHash(const FT_Bitmap& bitmap) {
    if (!bitmap.buffer || bitmap.rows == 0) return 0;
    const std::size_t pitch = static_cast<std::size_t>(bitmap.pitch < 0 ? -bitmap.pitch : bitmap.pitch);
    const std::size_t bytes = static_cast<std::size_t>(bitmap.rows) * pitch;
    std::uint64_t hash = 1469598103934665603ull;
    for (std::size_t index = 0; index < bytes; ++index) {
        hash ^= bitmap.buffer[index];
        hash *= 1099511628211ull;
    }
    return hash;
}

static const std::int32_t Glyph376Xy[] = {
    136, 0, 136, 680, 680, 680, 680, 0, 153, 17, 663, 17, 663, 663, 153, 663,
};
static const unsigned char Glyph376Tags[] = {1, 1, 1, 1, 1, 1, 1, 1};
static const unsigned short Glyph376Contours[] = {3, 7};
static constexpr unsigned Glyph376Flags = 256;

static const std::int32_t Glyph496Xy[] = {
    264, 0, 264, 1320, 1320, 1320, 1320, 0, 297, 33, 1287, 33, 1287, 1287, 297, 1287,
};
static const unsigned char Glyph496Tags[] = {1, 1, 1, 1, 1, 1, 1, 1};
static const unsigned short Glyph496Contours[] = {3, 7};
static constexpr unsigned Glyph496Flags = 0;

static const std::int32_t Glyph3Xy[] = {
    28, -89, 23, -53, 36, -56, 46, -56, 59, -56, 75, -47, 80, -39, 84, -33,
    92, -10, 93, -7, 95, 0, 7, 232, 50, 232, 98, 98, 107, 72, 115, 44,
    122, 71, 131, 97, 181, 232, 220, 232, 132, -4, 117, -42, 110, -57, 99, -76,
    72, -94, 53, -94, 42, -94,
};
static const unsigned char Glyph3Tags[] = {1, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0, 0, 1, 0};
static const unsigned short Glyph3Contours[] = {26};
static constexpr unsigned Glyph3Flags = 256;

static const std::int32_t Glyph996Xy[] = {
    181, 142, 44, 226, 32, 214, 23, 198, 19, 181, 122, 119, 31, 61, 23, 42,
    22, 27, 22, 9, 170, 105, 176, 118, 180, 130,
};
static const unsigned char Glyph996Tags[] = {1, 1, 2, 2, 1, 1, 1, 2, 2, 1, 1, 2, 2};
static const unsigned short Glyph996Contours[] = {12};
static constexpr unsigned Glyph996Flags = 260;

static const std::int32_t Glyph936Xy[] = {
    5850, 3663, 2863, 3663, 1600, 4375, 250, 5138, 250, 6975, 250, 8075, 838, 9475, 1000, 9863,
    1525, 10913, 1950, 10663, 1525, 9688, 1263, 8638, 1263, 8163, 1263, 6800, 2700, 6250, 3775, 5838,
    5850, 5838, 11175, 5838, 13163, 5838, 14513, 6350, 16125, 6963, 16125, 8075, 16125, 8913, 15513, 9488,
    15200, 9788, 14300, 10263, 13888, 9875, 12413, 11000, 11638, 11650, 11638, 12013, 11638, 14163, 12688, 15388,
    13663, 16513, 16050, 17413, 19575, 18788, 19575, 16625, 16963, 15750, 14825, 15025, 13950, 14588, 13213, 14213,
    13213, 13988, 13213, 13700, 14013, 13100, 14513, 12725, 15025, 12350, 16125, 11513, 17013, 10700, 17775, 10000,
    18438, 9250, 18850, 8788, 19763, 7663, 20350, 6950, 20913, 6475, 21675, 5838, 22238, 5838, 23875, 5838,
    23875, 3663, 22338, 3663, 21313, 3663, 20188, 4713, 19638, 5225, 18625, 6538, 18013, 7325, 17875, 7488,
    17563, 7863, 16925, 8475, 16925, 6250, 15538, 5000, 14050, 3663, 11113, 3663, 19575, 22200, 19575, 20088,
    16875, 19100, 14575, 17988, 12538, 17013, 11375, 16225, 11375, 17550, 11775, 18000, 14175, 19575, 15850, 20450,
    17725, 21438, 11298, 700, 10373, -1113, 8323, -63, 9273, 1750, 8448, -463, 7511, -2250, 5448, -1188,
    6423, 613,
};
static const unsigned char Glyph936Tags[] = {1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1};
static const unsigned short Glyph936Contours[] = {69, 80, 84, 88};
static constexpr unsigned Glyph936Flags = 0;

static void RenderLargeHash(GuestLibrary& guest, const char* module, FT_Render_Mode mode, const std::int32_t* xy,
                            std::size_t points, const unsigned char* tags, const unsigned short* contours,
                            std::size_t contourCount, unsigned flags, unsigned expectedWidth, unsigned expectedRows,
                            unsigned expectedPitch, unsigned expectedPixelMode, int expectedLeft, int expectedTop,
                            std::uint64_t expectedHash) {
    LargeOutline outline = MakeOutline(xy, points, tags, contours, contourCount, flags);
    FT_GlyphSlot_InternalRec internal{};
    FT_GlyphSlotRec slot = MakeSlot(guest.host, outline, internal);
    slot.outline.flags = flags;
    FT_Renderer renderer = Renderer(guest.host, module);
    REQUIRE(renderer->clazz->render_glyph(renderer, &slot, mode, nullptr) == 0);
    REQUIRE(slot.bitmap.width == expectedWidth);
    REQUIRE(slot.bitmap.rows == expectedRows);
    REQUIRE(slot.bitmap.pitch == expectedPitch);
    REQUIRE(slot.bitmap.pixel_mode == expectedPixelMode);
    REQUIRE(slot.bitmap_left == expectedLeft);
    REQUIRE(slot.bitmap_top == expectedTop);
    REQUIRE(slot.bitmap.buffer != nullptr);
    REQUIRE(BitmapHash(slot.bitmap) == expectedHash);
    REQUIRE(FT_Bitmap_Done(guest.host, &slot.bitmap) == 0);
}

static void TestRealGlyphs() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    RenderLargeHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, Glyph3Xy, 27, Glyph3Tags, Glyph3Contours,
                    1, Glyph3Flags, 12, 6, 12, 5, 0, 4, 0xa256c557b45d34bcull);
    REQUIRE(libraries.memory.broken == 0);
    RenderLargeHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, Glyph996Xy, 13, Glyph996Tags,
                    Glyph996Contours, 1, Glyph996Flags, 9, 4, 12, 5, 0, 4, 0xf062f42730e7d234ull);
    REQUIRE(libraries.memory.broken == 0);
    RenderLargeHash(libraries.guest, "raster5", FT_RENDER_MODE_NORMAL, Glyph936Xy, 89, Glyph936Tags,
                    Glyph936Contours, 4, Glyph936Flags, 369, 382, 372, 2, 4, 347, 0xb044bfa0975dcc1dull);
    REQUIRE(libraries.memory.broken == 0);
}

static void TestRaster5GrayPoolSplits() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    LargeOutline data = MakeOutline(Glyph936Xy, 89, Glyph936Tags, Glyph936Contours, 4, Glyph936Flags);
    FT_Outline outline{};
    outline.n_points = static_cast<short>(data.points.size());
    outline.n_contours = static_cast<short>(data.contours.size());
    outline.points = data.points.data();
    outline.tags = data.tags.data();
    outline.contours = data.contours.data();
    outline.flags = static_cast<short>(data.flags);
    FT_BBox cbox{};
    FT_Outline_Get_CBox(&outline, &cbox);
    std::int64_t xMin = 0, yMin = 0, xMax = 0, yMax = 0;
    REQUIRE(LegacySpan::Round<FT_Pos>(cbox.xMin, xMin));
    REQUIRE(LegacySpan::Round<FT_Pos>(cbox.xMax, xMax));
    REQUIRE(LegacySpan::Round<FT_Pos>(cbox.yMin, yMin));
    REQUIRE(LegacySpan::Round<FT_Pos>(cbox.yMax, yMax));
    cbox.xMin = static_cast<FT_Pos>(xMin);
    cbox.xMax = static_cast<FT_Pos>(xMax);
    cbox.yMin = static_cast<FT_Pos>(yMin);
    cbox.yMax = static_cast<FT_Pos>(yMax);
    std::uint64_t width = 0, rows = 0;
    REQUIRE(LegacySpan::Span(cbox.xMin, cbox.xMax, width));
    REQUIRE(LegacySpan::Span(cbox.yMin, cbox.yMax, rows));
    REQUIRE(width == 369);
    REQUIRE(rows == 382);
    FT_Outline_Translate(&outline, -cbox.xMin, -cbox.yMin);
    const unsigned pitch = static_cast<unsigned>((width + 3) & ~static_cast<std::uint64_t>(3));
    REQUIRE(pitch == 372);
    std::vector<unsigned char> pixels(pitch * rows);
    FT_Bitmap bitmap{};
    bitmap.rows = static_cast<unsigned>(rows);
    bitmap.width = static_cast<unsigned>(width);
    bitmap.pitch = static_cast<int>(pitch);
    bitmap.buffer = pixels.data();
    bitmap.num_grays = 256;
    bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
    FT_Raster_Params params{};
    params.target = &bitmap;
    params.source = &outline;
    params.flags = FT_RASTER_FLAG_AA;
    const std::size_t poolSizes[] = {16384, 12288, 8192};
    for (std::size_t poolSize : poolSizes) {
        std::vector<unsigned char> pool(poolSize);
        std::memset(pixels.data(), 0, pixels.size());
        renderer->clazz->raster_class->raster_reset(renderer->raster, pool.data(),
                                                    static_cast<long>(poolSize));
        REQUIRE(renderer->clazz->raster_class->raster_render(renderer->raster, &params) == 0);
        REQUIRE(BitmapHash(bitmap) == 0xb044bfa0975dcc1dull);
    }
    REQUIRE(libraries.memory.broken == 0);
}

static void TestRaster5GrayEmptyBand() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    const unsigned heights[] = {1, 2};
    for (unsigned height : heights) {
        const unsigned width = 1;
        std::vector<FT_Vector> points;
        std::vector<unsigned char> tags;
        std::vector<unsigned short> contours;
        for (unsigned index = 0; index < 2048; ++index) {
            const FT_Pos y = static_cast<FT_Pos>((index % height) * 64);
            points.push_back({0, y});
            points.push_back({64, y});
            points.push_back({64, y + 64});
            points.push_back({0, y + 64});
            tags.insert(tags.end(), 4, FT_CURVE_TAG_ON);
            contours.push_back(static_cast<unsigned short>(points.size() - 1));
        }
        FT_Outline outline{};
        outline.n_points = static_cast<short>(points.size());
        outline.n_contours = static_cast<short>(contours.size());
        outline.points = points.data();
        outline.tags = tags.data();
        outline.contours = contours.data();
        outline.flags = 0;
        std::vector<unsigned char> pixels(width * height);
        FT_Bitmap bitmap{};
        bitmap.rows = height;
        bitmap.width = width;
        bitmap.pitch = static_cast<int>(width);
        bitmap.buffer = pixels.data();
        bitmap.num_grays = 256;
        bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        FT_Raster_Params params{};
        params.target = &bitmap;
        params.source = &outline;
        params.flags = FT_RASTER_FLAG_AA;
        std::vector<unsigned char> pool(16384);
        renderer->clazz->raster_class->raster_reset(renderer->raster, pool.data(),
                                                    static_cast<long>(pool.size()));
        REQUIRE(renderer->clazz->raster_class->raster_render(renderer->raster, &params) == FT_Err_Invalid_Outline);
    }
    REQUIRE(libraries.memory.broken == 0);
}

static void TestRendererSelection() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer smooth = Renderer(libraries.guest.host, "smooth");
    REQUIRE(reinterpret_cast<FT_Renderer>(libraries.guest.host->cur_renderer) == smooth);
    LargeOutline outline = MakeOutline(Glyph3Xy, 27, Glyph3Tags, Glyph3Contours, 1, Glyph3Flags);
    FT_GlyphSlot_InternalRec firstInternal{};
    FT_GlyphSlotRec first = MakeSlot(libraries.guest.host, outline, firstInternal);
    first.outline.flags = Glyph3Flags;
    FakeFace firstFace(libraries.guest.host, &first);
    REQUIRE(FT_Render_Glyph(&first, FT_RENDER_MODE_LCD) == 0);
    REQUIRE(first.bitmap.buffer != nullptr);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &first.bitmap) == 0);
    void* module = FT_Get_Module_nid_postfix(&libraries.guest, "smooth-lcd");
    REQUIRE(module != nullptr);
    REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
    REQUIRE(reinterpret_cast<FT_Renderer>(libraries.guest.host->cur_renderer) == Renderer(libraries.guest.host, "smooth-lcd"));
    LargeOutline legacyOutline = MakeOutline(Glyph3Xy, 27, Glyph3Tags, Glyph3Contours, 1, Glyph3Flags);
    FT_GlyphSlot_InternalRec legacyInternal{};
    FT_GlyphSlotRec legacy = MakeSlot(libraries.guest.host, legacyOutline, legacyInternal);
    legacy.outline.flags = Glyph3Flags;
    FakeFace legacyFace(libraries.guest.host, &legacy);
    REQUIRE(FT_Render_Glyph(&legacy, FT_RENDER_MODE_LCD) == 0);
    REQUIRE(BitmapHash(legacy.bitmap) == 0xa256c557b45d34bcull);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &legacy.bitmap) == 0);
    REQUIRE(sceFreeTypeOlFtaRemoveModuleSmoothLcd_nid_no_patch(&libraries.guest) == 0);
    LargeOutline fallbackOutline = MakeOutline(Glyph3Xy, 27, Glyph3Tags, Glyph3Contours, 1, Glyph3Flags);
    FT_GlyphSlot_InternalRec fallbackInternal{};
    FT_GlyphSlotRec fallback = MakeSlot(libraries.guest.host, fallbackOutline, fallbackInternal);
    fallback.outline.flags = Glyph3Flags;
    FakeFace fallbackFace(libraries.guest.host, &fallback);
    REQUIRE(FT_Render_Glyph(&fallback, FT_RENDER_MODE_LCD) == 0);
    REQUIRE(fallback.bitmap.buffer != nullptr);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &fallback.bitmap) == 0);
}

static void TestRaster5Guard() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const struct {
        const std::int32_t* xy;
        const unsigned char* tags;
        const unsigned short* contours;
        unsigned points;
        unsigned contourCount;
        unsigned flags;
        int originX;
        int originY;
        unsigned width;
        unsigned rows;
        unsigned pitch;
        unsigned pixelMode;
        int left;
        int top;
        std::uint64_t hash;
    } cases[] = {
        {Glyph376Xy, Glyph376Tags, Glyph376Contours, 8, 2, Glyph376Flags, -79, -69, 8, 11, 8, 2, 1, 10,
         0x67d2daa5cc74b9fbull},
        {Glyph496Xy, Glyph496Tags, Glyph496Contours, 8, 2, Glyph496Flags, -137, 173, 16, 20, 16, 2, 2, 23,
         0x6eec8ecd1e7c1103ull},
    };
    for (const auto& entry : cases) {
        LargeOutline outline = MakeOutline(entry.xy, entry.points, entry.tags, entry.contours, entry.contourCount, entry.flags);
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
        FT_Vector origin{entry.originX, entry.originY};
        FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
        const FT_Error error = renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin);
        REQUIRE(error == 0);
        REQUIRE(slot.bitmap.width == entry.width);
        REQUIRE(slot.bitmap.rows == entry.rows);
        REQUIRE(slot.bitmap.pitch == entry.pitch);
        REQUIRE(slot.bitmap.pixel_mode == entry.pixelMode);
        REQUIRE(slot.bitmap_left == entry.left);
        REQUIRE(slot.bitmap_top == entry.top);
        REQUIRE(slot.bitmap.buffer != nullptr);
        GuardMemory::Check(libraries.memory, slot.bitmap.buffer, "bitmap");
        REQUIRE(libraries.memory.broken == 0);
        REQUIRE(BitmapHash(slot.bitmap) == entry.hash);
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
        REQUIRE(libraries.memory.broken == 0);
    }
}

static void TestRaster5Limits() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    const struct {
        int width;
        int height;
        FT_Render_Mode mode;
        FT_Error expected;
        unsigned expectedWidth;
        unsigned expectedRows;
        unsigned expectedPitch;
    } cases[] = {
        {16384, 2, FT_RENDER_MODE_NORMAL, FT_Err_Raster_Overflow, 0, 0, 0},
        {2, 16384, FT_RENDER_MODE_NORMAL, FT_Err_Raster_Overflow, 0, 0, 0},
        {32768, 1, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow, 0, 0, 0},
        {1, 32768, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow, 0, 0, 0},
        {65536, 2, FT_RENDER_MODE_NORMAL, FT_Err_Invalid_Argument, 0, 0, 0},
        {2, 65536, FT_RENDER_MODE_NORMAL, FT_Err_Invalid_Argument, 0, 0, 0},
        {65536, 2, FT_RENDER_MODE_LCD, FT_Err_Invalid_Argument, 0, 0, 0},
        {16383, 2, FT_RENDER_MODE_NORMAL, 0, 16383, 2, 16384},
        {16384, 1, FT_RENDER_MODE_LCD, 0, 16384, 1, 2048},
        {32767, 1, FT_RENDER_MODE_LCD, 0, 32767, 1, 4096},
        {32769, 1, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow, 0, 0, 0},
    };
    for (const auto& entry : cases) {
        OutlineData outline{};
        outline.points[0] = {0, 0};
        outline.points[1] = {entry.width * 64, 0};
        outline.points[2] = {0, entry.height * 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
        const FT_Error error = renderer->clazz->render_glyph(renderer, &slot, entry.mode, nullptr);
        REQUIRE(error == entry.expected);
        if (entry.expected == 0) {
            REQUIRE(slot.bitmap.width == entry.expectedWidth);
            REQUIRE(slot.bitmap.rows == entry.expectedRows);
            REQUIRE(slot.bitmap.pitch == entry.expectedPitch);
            REQUIRE(slot.bitmap.buffer != nullptr);
            REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
        }
    }
}

static void TestRaster5SpanEdges() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    const long long extreme = static_cast<long long>(std::numeric_limits<FT_Pos>::max());
    const long long least = static_cast<long long>(std::numeric_limits<FT_Pos>::min());
    const struct {
        long long xMin;
        long long xMax;
        FT_Error expected;
    } cases[] = {
        {-64, extreme - 64, FT_Err_Invalid_Argument},
        {-1, extreme - 1, FT_Err_Raster_Overflow},
        {-65, extreme - 64, FT_Err_Invalid_Argument},
        {least, extreme, FT_Err_Raster_Overflow},
        {0, extreme, FT_Err_Raster_Overflow},
        {least, extreme - 63, FT_Err_Invalid_Argument},
        {0, 64 * 16384, FT_Err_Raster_Overflow},
        {0, 64 * 16383, 0},
    };
    for (const auto& entry : cases) {
        OutlineData outline{};
        outline.points[0] = {static_cast<FT_Pos>(entry.xMin), 0};
        outline.points[1] = {static_cast<FT_Pos>(entry.xMax), 0};
        outline.points[2] = {static_cast<FT_Pos>(entry.xMin), 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, nullptr) == entry.expected);
    }
}

static void TestOutlineApiPitch() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const struct {
        const char* module;
        int width;
        int height;
        int pitch;
        unsigned long pixelMode;
        FT_Error expected;
    } cases[] = {
        {"raster5", 16, 16, 16, FT_PIXEL_MODE_GRAY, 0},
        {"raster5", 16, 16, 40000, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, -40000, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, 32768, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, 32767, FT_PIXEL_MODE_GRAY, 0},
        {"raster5", 16, 16, -32767, FT_PIXEL_MODE_GRAY, 0},
        {"raster5", 16, 16, -32768, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, 4, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"raster5", 16, 16, 0, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"raster5", 16, 16, 2, FT_PIXEL_MODE_MONO, 0},
        {"raster5", 16, 16, 40000, FT_PIXEL_MODE_MONO, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, -40000, FT_PIXEL_MODE_MONO, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, 32768, FT_PIXEL_MODE_MONO, 0},
        {"raster5", 16, 16, -32767, FT_PIXEL_MODE_MONO, 0},
        {"raster5", 16, 16, -32768, FT_PIXEL_MODE_MONO, FT_Err_Raster_Overflow},
        {"raster5", 16, 16, 1, FT_PIXEL_MODE_MONO, FT_Err_Invalid_Argument},
        {"raster5", 16, 16, 0, FT_PIXEL_MODE_MONO, FT_Err_Invalid_Argument},
        {"raster5", 70000, 0, 4, FT_PIXEL_MODE_GRAY, 0},
        {"raster5", 0, 20000, 4, FT_PIXEL_MODE_GRAY, 0},
        {"raster5", 16, 0, 0, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcd", 16, 16, 16, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcd", 16, 16, -16, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcd", 16, 16, 0, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcd", 16, 16, 4, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcd", 16, 16, 8, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcd", 16, 16, -8, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcd", 70000, 0, 4, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcd", 0, 20000, 4, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcdv", 16, 16, 16, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcdv", 16, 16, -16, FT_PIXEL_MODE_GRAY, 0},
        {"smooth-lcdv", 16, 16, 0, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcdv", 16, 16, 4, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcdv", 16, 16, 8, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcdv", 16, 16, -8, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {"smooth-lcdv", 0, 20000, 4, FT_PIXEL_MODE_GRAY, 0},
    };
    for (const auto& entry : cases) {
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, entry.module);
        REQUIRE(module != nullptr);
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
        OutlineData outline{};
        outline.points[0] = {0, 0};
        outline.points[1] = {static_cast<FT_Pos>(entry.width) * 64, 0};
        outline.points[2] = {0, static_cast<FT_Pos>(entry.height) * 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_Outline native{};
        native.n_points = outline.pointCount;
        native.n_contours = outline.contourCount;
        native.points = outline.points;
        native.tags = outline.tags;
        native.contours = outline.contours;
        const int absPitch = entry.pitch < 0 ? -entry.pitch : entry.pitch;
        const std::size_t bytes = static_cast<std::size_t>(absPitch ? absPitch : 1) * static_cast<std::size_t>(entry.height ? entry.height : 1);
        std::vector<unsigned char> pixels(bytes, 0);
        FT_Bitmap bitmap{};
        bitmap.rows = static_cast<unsigned>(entry.height);
        bitmap.width = static_cast<unsigned>(entry.width);
        bitmap.pitch = entry.pitch;
        bitmap.buffer = pixels.data();
        bitmap.num_grays = 256;
        bitmap.pixel_mode = static_cast<unsigned char>(entry.pixelMode);
        const FT_Error error = FT_Outline_Get_Bitmap(libraries.guest.host, &native, &bitmap);
        if (error != entry.expected)
            std::fprintf(stderr, "pitch case %s %dx%d pitch=%d got=%d want=%d\n", entry.module, entry.width, entry.height, entry.pitch, error, entry.expected);
        REQUIRE(error == entry.expected);
    }
    std::vector<unsigned char> wideRows[2];
    const int pitches[2] = {16, 32767};
    for (int index = 0; index < 2; ++index) {
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, "raster5");
        REQUIRE(module != nullptr);
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
        OutlineData outline{};
        outline.points[0] = {0, 0};
        outline.points[1] = {16 * 64, 0};
        outline.points[2] = {8 * 64 + 32, 16 * 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int point = 0; point < 3; ++point) outline.tags[point] = FT_CURVE_TAG_ON;
        FT_Outline native{};
        native.n_points = outline.pointCount;
        native.n_contours = outline.contourCount;
        native.points = outline.points;
        native.tags = outline.tags;
        native.contours = outline.contours;
        std::vector<unsigned char> pixels(static_cast<std::size_t>(pitches[index]) * 16, 0);
        FT_Bitmap bitmap{};
        bitmap.rows = 16;
        bitmap.width = 16;
        bitmap.pitch = pitches[index];
        bitmap.buffer = pixels.data();
        bitmap.num_grays = 256;
        bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        REQUIRE(FT_Outline_Get_Bitmap(libraries.guest.host, &native, &bitmap) == 0);
        for (int row = 0; row < 16; ++row)
            wideRows[index].insert(wideRows[index].end(), pixels.begin() + row * pitches[index], pixels.begin() + row * pitches[index] + 16);
    }
    REQUIRE(wideRows[0] == wideRows[1]);
}

static void TestRaster5DirectFlag() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    void* module = FT_Get_Module_nid_postfix(&libraries.guest, "raster5");
    REQUIRE(module != nullptr);
    REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
    OutlineData outline{};
    outline.points[0] = {0, 0};
    outline.points[1] = {16 * 64, 0};
    outline.points[2] = {0, 2 * 64};
    outline.pointCount = 3;
    outline.contours[0] = 2;
    outline.contourCount = 1;
    for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
    FT_Outline native{};
    native.n_points = outline.pointCount;
    native.n_contours = outline.contourCount;
    native.points = outline.points;
    native.tags = outline.tags;
    native.contours = outline.contours;
    std::vector<unsigned char> pixels(16 * 20000, 0);
    FT_Bitmap bitmap{};
    bitmap.rows = 20000;
    bitmap.width = 16;
    bitmap.pitch = 16;
    bitmap.buffer = pixels.data();
    bitmap.num_grays = 256;
    bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
    FT_Raster_Params params{};
    params.target = &bitmap;
    params.source = &native;
    params.flags = FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_AA;
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    REQUIRE(renderer->raster_render(renderer->raster, &params) == FT_Err_Cannot_Render_Glyph);
}

static void TestRendererSetMode() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FreeType::GuestParameter parameter{};
    parameter.tag = (static_cast<std::uint64_t>('p') << 24) | (static_cast<std::uint64_t>('a') << 16) |
                    (static_cast<std::uint64_t>('l') << 8) | static_cast<std::uint64_t>('5');
    unsigned char palette[5] = {0, 64, 128, 192, 255};
    parameter.data = palette;
    for (const char* name : {"smooth-lcd", "smooth-lcdv", "raster5"}) {
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, name);
        REQUIRE(module != nullptr);
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 1, &parameter) == 0);
    }
}

static void TestGuestSetModePalette() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FreeType::GuestParameter parameter{};
    parameter.tag = (static_cast<std::uint64_t>('p') << 24) | (static_cast<std::uint64_t>('a') << 16) |
                    (static_cast<std::uint64_t>('l') << 8) | static_cast<std::uint64_t>('5');
    auto* invalid = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10));
    parameter.data = invalid;
    for (const char* name : {"smooth-lcd", "smooth-lcdv", "raster5"}) {
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, name);
        REQUIRE(module != nullptr);
        const FT_Error expected = std::strcmp(name, "raster5") == 0 ? FT_Err_Invalid_Argument : 0;
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 1, &parameter) == expected);
    }
    unsigned char palette[5] = {10, 20, 30, 40, 50};
    parameter.data = palette;
    void* module = FT_Get_Module_nid_postfix(&libraries.guest, "raster5");
    REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 1, &parameter) == 0);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    OutlineData outline = Triangle();
    FT_GlyphSlot_InternalRec internal{};
    FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
    REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, nullptr) == 0);
    REQUIRE(slot.bitmap.buffer != nullptr);
    unsigned colored = 0;
    for (unsigned row = 0; row < slot.bitmap.rows; ++row) {
        const unsigned char* line = slot.bitmap.buffer + row * slot.bitmap.pitch;
        for (unsigned column = 0; column < slot.bitmap.width; ++column) {
            const unsigned char value = line[column];
            if (value == 0) continue;
            ++colored;
            bool found = false;
            for (unsigned char entry : palette) found = found || value == entry;
            REQUIRE(found);
        }
    }
    REQUIRE(colored > 0);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
}

static void TestRaster5SmallWidths() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    const struct {
        int width;
        unsigned char bytes[32];
    } cases[] = {
        {1, {0x3f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00,
             0x7f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00}},
        {2, {0x3f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
             0xff, 0x00, 0x00, 0x00, 0xff, 0x7f, 0x00, 0x00, 0xff, 0x7f, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00}},
        {3, {0x3f, 0x00, 0x00, 0x00, 0x7f, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0xff, 0x3f, 0x00, 0x00,
             0xff, 0xbf, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x7f, 0x00, 0xff, 0xff, 0xbf, 0x00}},
        {4, {0x3f, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x00, 0xff, 0x3f, 0x00, 0x00, 0xff, 0xbf, 0x00, 0x00,
             0xff, 0xff, 0x3f, 0x00, 0xff, 0xff, 0xbf, 0x00, 0xff, 0xff, 0xff, 0x3f, 0xff, 0xff, 0xff, 0xbf}},
    };
    for (const auto& entry : cases) {
        OutlineData outline{};
        outline.points[0] = {0, 0};
        outline.points[1] = {static_cast<FT_Pos>(entry.width) * 64, 0};
        outline.points[2] = {0, 8 * 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, nullptr) == 0);
        REQUIRE(slot.bitmap.width == static_cast<unsigned>(entry.width));
        REQUIRE(slot.bitmap.rows == 8);
        REQUIRE(slot.bitmap.pitch == 4);
        REQUIRE(slot.bitmap.pixel_mode == FT_PIXEL_MODE_GRAY);
        REQUIRE(slot.bitmap_left == 0);
        REQUIRE(slot.bitmap_top == 8);
        REQUIRE(slot.bitmap.buffer != nullptr);
        CheckBitmap(slot.bitmap.buffer, entry.bytes, 32);
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
}

static void TestRaster5DirectOffset() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    void* module = FT_Get_Module_nid_postfix(&libraries.guest, "raster5");
    REQUIRE(module != nullptr);
    REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
    const struct {
        int width;
        int rows;
        int pitch;
        FT_Vector points[4];
        unsigned char tags[4];
        int pointCount;
        int contour;
        bool empty;
    } cases[] = {
        {37, 14, 40, {{4544, 0}, {5891, 0}, {4544, 1110}, {0, 0}}, {1, 1, 0, 0}, 3, 2, true},
        {1, 19, 4, {{320, -320}, {327, -320}, {320, 1572}, {0, 0}}, {1, 1, 0, 0}, 3, 2, true},
        {37, 14, 40, {{2560, 128}, {3072, 128}, {3072, 640}, {2560, 640}}, {1, 1, 1, 1}, 4, 3, true},
        {37, 14, 40, {{4544, 128}, {5056, 128}, {5056, 640}, {4544, 640}}, {1, 1, 1, 1}, 4, 3, true},
        {1, 19, 4, {{320, 128}, {832, 128}, {832, 640}, {320, 640}}, {1, 1, 1, 1}, 4, 3, true},
        {37, 14, 40, {{128, 128}, {640, 128}, {640, 640}, {128, 640}}, {1, 1, 1, 1}, 4, 3, false},
    };
    constexpr std::size_t prefix = 64;
    constexpr std::size_t suffix = 512;
    for (const auto& entry : cases) {
        const std::size_t claimed = static_cast<std::size_t>(entry.pitch) * static_cast<std::size_t>(entry.rows);
        std::vector<unsigned char> storage(prefix + claimed + suffix, 0xCD);
        for (std::size_t index = 0; index < prefix; ++index) storage[index] = 0xAB;
        std::memset(storage.data() + prefix, 0, claimed);
        FT_Outline outline{};
        unsigned short contourValue = static_cast<unsigned short>(entry.contour);
        outline.n_points = static_cast<short>(entry.pointCount);
        outline.n_contours = 1;
        outline.points = const_cast<FT_Vector*>(entry.points);
        outline.tags = const_cast<unsigned char*>(entry.tags);
        outline.contours = &contourValue;
        FT_Bitmap bitmap{};
        bitmap.rows = static_cast<unsigned>(entry.rows);
        bitmap.width = static_cast<unsigned>(entry.width);
        bitmap.pitch = entry.pitch;
        bitmap.buffer = storage.data() + prefix;
        bitmap.num_grays = 256;
        bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        REQUIRE(FT_Outline_Get_Bitmap(libraries.guest.host, &outline, &bitmap) == 0);
        for (std::size_t index = 0; index < prefix; ++index) REQUIRE(storage[index] == 0xAB);
        for (std::size_t index = prefix + claimed; index < storage.size(); ++index) REQUIRE(storage[index] == 0xCD);
        unsigned long long sum = 0;
        for (std::size_t index = prefix; index < prefix + claimed; ++index) sum += storage[index];
        if (entry.empty)
            REQUIRE(sum == 0);
        else
            REQUIRE(sum > 0);
    }
}

static void TestCoordinateLimits() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    const FT_Pos posMin = std::numeric_limits<FT_Pos>::min();
    const FT_Pos intMin = static_cast<FT_Pos>(std::numeric_limits<FT_Int>::min());
    const struct {
        const char* module;
        FT_Pos x;
        FT_Pos y;
        FT_Render_Mode mode;
        FT_Error expected;
    } cases[] = {
        {"raster5", posMin, 0, FT_RENDER_MODE_NORMAL, FT_Err_Raster_Overflow},
        {"raster5", 0, posMin, FT_RENDER_MODE_NORMAL, FT_Err_Raster_Overflow},
        {"raster5", static_cast<FT_Pos>(posMin + 64), 0, FT_RENDER_MODE_NORMAL, 0},
        {"smooth-lcd", intMin, 0, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow},
        {"smooth-lcd", 0, intMin, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow},
        {"smooth-lcd", posMin, 0, FT_RENDER_MODE_LCD, FT_Err_Raster_Overflow},
        {"smooth-lcd", static_cast<FT_Pos>(intMin + 64), 0, FT_RENDER_MODE_LCD, 0},
        {"smooth-lcdv", intMin, 0, FT_RENDER_MODE_LCD_V, FT_Err_Raster_Overflow},
        {"smooth-lcdv", static_cast<FT_Pos>(intMin + 64), 0, FT_RENDER_MODE_LCD_V, 0},
    };
    for (const auto& entry : cases) {
        FT_Renderer renderer = Renderer(libraries.guest.host, entry.module);
        OutlineData outline{};
        outline.points[0] = {entry.x, entry.y};
        outline.points[1] = {static_cast<FT_Pos>(entry.x + 640), entry.y};
        outline.points[2] = {entry.x, static_cast<FT_Pos>(entry.y + 640)};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, outline, internal);
        const FT_Error error = renderer->clazz->render_glyph(renderer, &slot, entry.mode, nullptr);
        REQUIRE(error == entry.expected);
        if (error == 0) {
            REQUIRE(slot.bitmap.buffer != nullptr);
            REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
        }
    }
}

static void TestSpanArithmetic() {
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
    constexpr std::int32_t kMax32 = std::numeric_limits<std::int32_t>::max();
    constexpr std::int32_t kMin32 = std::numeric_limits<std::int32_t>::min();
    std::int64_t roundedLow = 0;
    std::int64_t roundedHigh = 0;

    REQUIRE(LegacySpan::Fits<std::int32_t>(kMax32));
    REQUIRE(!LegacySpan::Fits<std::int32_t>(static_cast<std::int64_t>(kMax32) + 1));
    REQUIRE(LegacySpan::Fits<std::int32_t>(kMin32));
    REQUIRE(!LegacySpan::Fits<std::int32_t>(static_cast<std::int64_t>(kMin32) - 1));
    REQUIRE(LegacySpan::Fits<std::int64_t>(kMax));
    REQUIRE(LegacySpan::Fits<std::int64_t>(kMin));

    REQUIRE(LegacySpan::Round<std::int64_t>(0, roundedLow) && roundedLow == 0);
    REQUIRE(LegacySpan::Round<std::int64_t>(512, roundedLow) && roundedLow == 512);
    REQUIRE(LegacySpan::Round<std::int64_t>(-1, roundedLow) && roundedLow == 0);
    REQUIRE(!LegacySpan::Round<std::int64_t>(kMax - 15, roundedLow));
    REQUIRE(!LegacySpan::Round<std::int32_t>(static_cast<std::int64_t>(kMax32) - 15, roundedLow));
    REQUIRE(LegacySpan::Round<std::int64_t>(kMax - 64, roundedLow));

    REQUIRE(LegacySpan::FloorCeil<std::int64_t>(-1, 63, roundedLow, roundedHigh));
    REQUIRE(roundedLow == -64 && roundedHigh == 64);
    REQUIRE(!LegacySpan::FloorCeil<std::int64_t>(kMin, kMax, roundedLow, roundedHigh));
    REQUIRE(LegacySpan::FloorCeil<std::int64_t>(kMin, kMax - 63, roundedLow, roundedHigh));
    REQUIRE(roundedLow == kMin);

    REQUIRE(LegacySpan::Negatable<std::int32_t>(static_cast<std::int64_t>(kMin32) + 1));
    REQUIRE(!LegacySpan::Negatable<std::int32_t>(kMin32));
    REQUIRE(LegacySpan::Negatable<std::int64_t>(kMin + 1));
    REQUIRE(!LegacySpan::Negatable<std::int64_t>(kMin));

    REQUIRE(LegacySpan::Shiftable<std::int32_t>(static_cast<std::int64_t>(kMin32) + 1));
    REQUIRE(!LegacySpan::Shiftable<std::int32_t>(kMin32));
    REQUIRE(LegacySpan::Shiftable<std::int32_t>(kMax32));
    REQUIRE(!LegacySpan::Shiftable<std::int32_t>(static_cast<std::int64_t>(kMax32) + 1));

    std::uint64_t span = 0;
    REQUIRE(LegacySpan::Span<std::int64_t>(kMin, kMax, span));
    REQUIRE(span > 0xFFFF);
    REQUIRE(LegacySpan::Span<std::int64_t>(64, 64 * 16384, span));
    REQUIRE(span == 16383);
    REQUIRE(!LegacySpan::Span<std::int64_t>(100, 50, span));
}

static void TestOutlineApiLimits() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    void* module = FT_Get_Module_nid_postfix(&libraries.guest, "raster5");
    REQUIRE(module != nullptr);
    REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
    const struct {
        int width;
        int height;
        unsigned long pixelMode;
        FT_Error expected;
    } cases[] = {
        {16384, 2, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {8, 20000, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {65535, 2, FT_PIXEL_MODE_GRAY, FT_Err_Raster_Overflow},
        {65536, 2, FT_PIXEL_MODE_GRAY, FT_Err_Invalid_Argument},
        {16383, 2, FT_PIXEL_MODE_GRAY, 0},
        {32767, 2, FT_PIXEL_MODE_MONO, 0},
        {32768, 2, FT_PIXEL_MODE_MONO, FT_Err_Raster_Overflow},
        {65535, 2, FT_PIXEL_MODE_MONO, FT_Err_Raster_Overflow},
        {65536, 2, FT_PIXEL_MODE_MONO, FT_Err_Invalid_Argument},
    };
    for (const auto& entry : cases) {
        OutlineData outline{};
        outline.points[0] = {0, 0};
        outline.points[1] = {static_cast<FT_Pos>(entry.width) * 64, 0};
        outline.points[2] = {0, static_cast<FT_Pos>(entry.height) * 64};
        outline.pointCount = 3;
        outline.contours[0] = 2;
        outline.contourCount = 1;
        for (int index = 0; index < 3; ++index) outline.tags[index] = FT_CURVE_TAG_ON;
        FT_Outline native{};
        native.n_points = outline.pointCount;
        native.n_contours = outline.contourCount;
        native.points = outline.points;
        native.tags = outline.tags;
        native.contours = outline.contours;
        const int pitch = entry.pixelMode == FT_PIXEL_MODE_MONO ? ((entry.width + 15) >> 4) << 1 : ((entry.width + 3) / 4) * 4;
        std::vector<unsigned char> pixels(static_cast<std::size_t>(pitch) * static_cast<std::size_t>(entry.height), 0);
        FT_Bitmap bitmap{};
        bitmap.rows = static_cast<unsigned>(entry.height);
        bitmap.width = static_cast<unsigned>(entry.width);
        bitmap.pitch = pitch;
        bitmap.buffer = pixels.data();
        bitmap.num_grays = 256;
        bitmap.pixel_mode = static_cast<unsigned char>(entry.pixelMode);
        REQUIRE(FT_Outline_Get_Bitmap(libraries.guest.host, &native, &bitmap) == entry.expected);
    }
}

static OutlineData CubicRun(int count) {
    OutlineData data{};
    data.points[0] = {0, 0};
    data.tags[0] = FT_CURVE_TAG_ON;
    for (int index = 0; index < count; ++index) {
        data.points[index + 1] = {200 + index * 300, index % 2 ? 900 : 400};
        data.tags[index + 1] = FT_CURVE_TAG_CUBIC;
    }
    data.points[count + 1] = {200 + count * 300, 0};
    data.tags[count + 1] = FT_CURVE_TAG_ON;
    data.pointCount = static_cast<short>(count + 2);
    data.contours[0] = static_cast<unsigned short>(count + 1);
    data.contourCount = 1;
    return data;
}

static void RenderOutlineHash(GuestLibrary& guest, const char* module, FT_Render_Mode mode, OutlineData data,
                              unsigned flags, FT_Error expected, unsigned expectedWidth, unsigned expectedRows,
                              unsigned expectedPitch, unsigned expectedPixelMode, std::uint64_t expectedHash) {
    FT_GlyphSlot_InternalRec internal{};
    FT_GlyphSlotRec slot = MakeSlot(guest.host, data, internal);
    slot.outline.flags = flags;
    FT_Renderer renderer = Renderer(guest.host, module);
    const FT_Error error = renderer->clazz->render_glyph(renderer, &slot, mode, nullptr);
    REQUIRE(error == expected);
    if (expected != 0) return;
    REQUIRE(slot.format == FT_GLYPH_FORMAT_BITMAP);
    REQUIRE(slot.bitmap.width == expectedWidth);
    REQUIRE(slot.bitmap.rows == expectedRows);
    REQUIRE(slot.bitmap.pitch == expectedPitch);
    REQUIRE(slot.bitmap.pixel_mode == expectedPixelMode);
    REQUIRE(slot.bitmap.buffer != nullptr);
    REQUIRE(BitmapHash(slot.bitmap) == expectedHash);
    REQUIRE(FT_Bitmap_Done(guest.host, &slot.bitmap) == 0);
}

static void TestSmoothDecompose() {
    Libraries libraries;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, CubicRun(2), 0, 0, 39, 15, 40, 5,
                      0x53775135d893cb9eull);
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, CubicRun(3), 0, 0, 54, 15, 56, 5,
                      0x74ca7a6ca74609deull);
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, CubicRun(4), 0, 1, 0, 0, 0, 0, 0);
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, CubicRun(5), 0, 0, 81, 15, 84, 5,
                      0x309cbcc98fea1e9bull);
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, CubicRun(6), 0, 0, 96, 15, 96, 5,
                      0xa4506925ef501b45ull);
    OutlineData cubicConic{};
    cubicConic.points[0] = {0, 0};
    cubicConic.points[1] = {600, 900};
    cubicConic.points[2] = {1200, 900};
    cubicConic.points[3] = {1800, 0};
    cubicConic.tags[0] = FT_CURVE_TAG_ON;
    cubicConic.tags[1] = FT_CURVE_TAG_CUBIC;
    cubicConic.tags[2] = FT_CURVE_TAG_CUBIC;
    cubicConic.tags[3] = FT_CURVE_TAG_CONIC;
    cubicConic.pointCount = 4;
    cubicConic.contours[0] = 3;
    cubicConic.contourCount = 1;
    RenderOutlineHash(libraries.guest, "smooth-lcd", FT_RENDER_MODE_LCD, cubicConic, 0, 0, 87, 15, 88, 5,
                      0x10cc5029f3e4fbc3ull);
    RenderOutlineHash(libraries.guest, "smooth-lcdv", FT_RENDER_MODE_LCD_V, cubicConic, 0, 0, 29, 45, 29, 6,
                      0x7b2a4c371a573801ull);
}

static void TestRasterPoolFailure() {
    GuardedLibraries libraries;
    libraries.memory.failSize = 16384;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    REQUIRE(FT_Get_Module(libraries.guest.host, "raster5") != nullptr);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    OutlineData triangle = Triangle();
    FT_GlyphSlot_InternalRec internal{};
    FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, triangle, internal);
    REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, nullptr) == FT_Err_Out_Of_Memory);
    REQUIRE(FT_Get_Module(libraries.guest.host, "raster5") != nullptr);
    REQUIRE(libraries.memory.broken == 0);
    libraries.memory.failSize = 0;
    FT_GlyphSlot_InternalRec retryInternal{};
    OutlineData retryOutline = Triangle();
    FT_GlyphSlotRec retry = MakeSlot(libraries.guest.host, retryOutline, retryInternal);
    REQUIRE(renderer->clazz->render_glyph(renderer, &retry, FT_RENDER_MODE_NORMAL, nullptr) == 0);
    REQUIRE(retry.bitmap.buffer != nullptr);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &retry.bitmap) == 0);
    REQUIRE(libraries.memory.broken == 0);
}

static void TestOutlineApiBeforeRender() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    sceFreeTypeOlFtaAddModuleSmoothLcdv_nid_no_patch(&libraries.guest);
    const struct {
        const char* name;
        FT_Render_Mode mode;
        unsigned pixelMode;
    } cases[] = {
        {"raster5", FT_RENDER_MODE_NORMAL, FT_PIXEL_MODE_GRAY},
        {"smooth-lcd", FT_RENDER_MODE_LCD, FT_PIXEL_MODE_GRAY},
        {"smooth-lcdv", FT_RENDER_MODE_LCD_V, FT_PIXEL_MODE_GRAY},
    };
    for (const auto& entry : cases) {
        void* module = FT_Get_Module_nid_postfix(&libraries.guest, entry.name);
        REQUIRE(module != nullptr);
        REQUIRE(FT_Set_Renderer_nid_postfix(&libraries.guest, module, 0, nullptr) == 0);
        REQUIRE(reinterpret_cast<FT_Renderer>(libraries.guest.host->cur_renderer) ==
                Renderer(libraries.guest.host, entry.name));
        const FreeType::GuestVector corners[4] = {{64, 64}, {12 * 64, 64}, {12 * 64, 12 * 64}, {64, 12 * 64}};
        unsigned char pixels[16 * 16] = {};
        FreeType::GuestBitmap bitmap{};
        bitmap.rows = 16;
        bitmap.width = 16;
        bitmap.pitch = 16;
        bitmap.buffer = pixels;
        bitmap.num_grays = 256;
        bitmap.pixel_mode = entry.pixelMode;
        FreeType::GuestOutline outline{};
        outline.n_contours = 1;
        outline.n_points = 4;
        std::vector<FreeType::GuestVector> points(std::begin(corners), std::end(corners));
        std::vector<unsigned char> tags{1, 1, 1, 1};
        std::vector<std::uint16_t> fonts{3};
        outline.points = points.data();
        outline.tags = tags.data();
        outline.contours = fonts.data();
        outline.flags = 0;
        const int outlineError = FT_Outline_Get_Bitmap_nid_postfix(&libraries.guest, &outline, &bitmap);
        unsigned sum = 0;
        for (unsigned char pixel : pixels) sum += pixel;
        REQUIRE(outlineError == 0);
        REQUIRE(sum == 30855);
        REQUIRE(libraries.memory.broken == 0);
        FreeType::GuestRasterParams params{};
        params.target = &bitmap;
        params.flags = FT_RASTER_FLAG_AA;
        std::memset(pixels, 0, sizeof(pixels));
        REQUIRE(FT_Outline_Render_nid_postfix(&libraries.guest, &outline, &params) == 0);
        sum = 0;
        for (unsigned char pixel : pixels) sum += pixel;
        REQUIRE(sum == 30855);
        REQUIRE(libraries.memory.broken == 0);
    }
}

struct ReentrantRender {
    FT_Renderer renderer = nullptr;
    FT_Error error = -1;
    FT_Bitmap bitmap{};
};

static void RenderFromAllocator(void* context) {
    auto* state = static_cast<ReentrantRender*>(context);
    FT_GlyphSlot_InternalRec internal{};
    OutlineData triangle = Triangle();
    FT_GlyphSlotRec slot = MakeSlot(state->renderer->root.library, triangle, internal);
    state->error = state->renderer->clazz->render_glyph(state->renderer, &slot, FT_RENDER_MODE_NORMAL, nullptr);
    state->bitmap = slot.bitmap;
}

static void TestRasterPoolReentrancy() {
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    ReentrantRender nested;
    nested.renderer = Renderer(libraries.guest.host, "raster5");
    libraries.memory.reenter = RenderFromAllocator;
    libraries.memory.reenterContext = &nested;
    libraries.memory.reenterAfterAdd = true;
    sceFreeTypeOlFtaAddModuleSmoothLcd_nid_no_patch(&libraries.guest);
    libraries.memory.reenter = nullptr;
    REQUIRE(libraries.memory.reentered);
    REQUIRE(nested.error == 0);
    REQUIRE(nested.bitmap.buffer != nullptr);
    REQUIRE(libraries.memory.broken == 0);
    REQUIRE(FT_Bitmap_Done(libraries.guest.host, &nested.bitmap) == 0);
    REQUIRE(libraries.memory.broken == 0);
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

static void TestRaster5OriginAndErrorCleanup() {
    auto allocOwnedBitmap = [](FT_Library library, FT_GlyphSlotRec& slot, long bytes) {
        FT_Memory memory = library->memory;
        slot.bitmap.buffer = static_cast<unsigned char*>(memory->alloc(memory, bytes));
        REQUIRE(slot.bitmap.buffer != nullptr);
        slot.internal->flags |= FT_GLYPH_OWN_BITMAP;
        return slot.bitmap.buffer;
    };
    {
        GuardedLibraries libraries;
        libraries.memory.failSize = 16384;
        sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
        FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
        OutlineData data = Square();
        const OutlineData original = data;
        FT_Vector origin{64, -128};
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, data, internal);
        unsigned char* existing = allocOwnedBitmap(libraries.guest.host, slot, 4);
        const std::size_t liveBefore = libraries.memory.liveAllocs;
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin) == FT_Err_Out_Of_Memory);
        libraries.memory.failSize = 0;
        REQUIRE(slot.format == FT_GLYPH_FORMAT_OUTLINE);
        REQUIRE(slot.bitmap.buffer == existing);
        REQUIRE((slot.internal->flags & FT_GLYPH_OWN_BITMAP) != 0);
        REQUIRE(libraries.memory.liveAllocs == liveBefore);
        for (int index = 0; index < original.pointCount; ++index) {
            REQUIRE(data.points[index].x == original.points[index].x);
            REQUIRE(data.points[index].y == original.points[index].y);
        }
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
    GuardedLibraries libraries;
    sceFreeTypeOlFtaAddModuleRaster5_nid_no_patch(&libraries.guest);
    FT_Renderer renderer = Renderer(libraries.guest.host, "raster5");
    OutlineData data = Square();
    const OutlineData original = data;
    FT_Vector origin{64, -128};
    int firstLeft = 0;
    int firstTop = 0;
    std::uint64_t firstHash = 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, data, internal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin) == 0);
        REQUIRE(slot.format == FT_GLYPH_FORMAT_BITMAP);
        REQUIRE(slot.bitmap_left == 2);
        REQUIRE(slot.bitmap_top == 5);
        for (int index = 0; index < original.pointCount; ++index) {
            REQUIRE(data.points[index].x == original.points[index].x);
            REQUIRE(data.points[index].y == original.points[index].y);
        }
        if (attempt == 0) {
            firstLeft = slot.bitmap_left;
            firstTop = slot.bitmap_top;
            firstHash = BitmapHash(slot.bitmap);
        } else {
            REQUIRE(slot.bitmap_left == firstLeft);
            REQUIRE(slot.bitmap_top == firstTop);
            REQUIRE(BitmapHash(slot.bitmap) == firstHash);
        }
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
    {
        OutlineData refData = Square();
        FT_Vector refOrigin = original.points[0];
        FT_GlyphSlot_InternalRec refInternal{};
        FT_GlyphSlotRec refSlot = MakeSlot(libraries.guest.host, refData, refInternal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &refSlot, FT_RENDER_MODE_NORMAL, &refOrigin) == 0);
        const unsigned refWidth = refSlot.bitmap.width;
        const unsigned refRows = refSlot.bitmap.rows;
        const unsigned refPitch = refSlot.bitmap.pitch;
        const int refLeft = refSlot.bitmap_left;
        const int refTop = refSlot.bitmap_top;
        const std::uint64_t refHash = BitmapHash(refSlot.bitmap);
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &refSlot.bitmap) == 0);

        FT_Vector* aliasedOrigin = &data.points[0];
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, data, internal);
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, aliasedOrigin) == 0);
        REQUIRE(slot.format == FT_GLYPH_FORMAT_BITMAP);
        REQUIRE(slot.bitmap.width == refWidth);
        REQUIRE(slot.bitmap.rows == refRows);
        REQUIRE(slot.bitmap.pitch == refPitch);
        REQUIRE(slot.bitmap_left == refLeft);
        REQUIRE(slot.bitmap_top == refTop);
        REQUIRE(BitmapHash(slot.bitmap) == refHash);
        for (int index = 0; index < original.pointCount; ++index) {
            REQUIRE(data.points[index].x == original.points[index].x);
            REQUIRE(data.points[index].y == original.points[index].y);
        }
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
    {
        OutlineData minData = Square();
        const OutlineData minOriginal = minData;
        const FT_Pos posMin = std::numeric_limits<FT_Pos>::min();
        FT_Vector minOrigin{posMin, posMin};
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, minData, internal);
        const FT_Error error = renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &minOrigin);
        REQUIRE(error == 0 || error == FT_Err_Raster_Overflow);
        for (int index = 0; index < minOriginal.pointCount; ++index) {
            REQUIRE(minData.points[index].x == minOriginal.points[index].x);
            REQUIRE(minData.points[index].y == minOriginal.points[index].y);
        }
        if (error == 0) {
            REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
        } else {
            REQUIRE(slot.bitmap.buffer == nullptr);
            REQUIRE((slot.internal->flags & FT_GLYPH_OWN_BITMAP) == 0);
        }
    }
    {
        OutlineData oversized{};
        oversized.points[0] = {0, 0};
        oversized.points[1] = {16384 * 64, 0};
        oversized.points[2] = {0, 2 * 64};
        oversized.pointCount = 3;
        oversized.contours[0] = 2;
        oversized.contourCount = 1;
        for (int index = 0; index < 3; ++index) oversized.tags[index] = FT_CURVE_TAG_ON;
        const OutlineData oversizedOriginal = oversized;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, oversized, internal);
        unsigned char* existing = allocOwnedBitmap(libraries.guest.host, slot, 4);
        const std::size_t liveBefore = libraries.memory.liveAllocs;
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin) == FT_Err_Raster_Overflow);
        REQUIRE(slot.format == FT_GLYPH_FORMAT_OUTLINE);
        REQUIRE(slot.bitmap.buffer == existing);
        REQUIRE((slot.internal->flags & FT_GLYPH_OWN_BITMAP) != 0);
        REQUIRE(libraries.memory.liveAllocs == liveBefore);
        for (int index = 0; index < oversizedOriginal.pointCount; ++index) {
            REQUIRE(oversized.points[index].x == oversizedOriginal.points[index].x);
            REQUIRE(oversized.points[index].y == oversizedOriginal.points[index].y);
        }
        REQUIRE(FT_Bitmap_Done(libraries.guest.host, &slot.bitmap) == 0);
    }
    {
        OutlineData failing = Square();
        const OutlineData failingOriginal = failing;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot = MakeSlot(libraries.guest.host, failing, internal);
        const std::size_t liveBefore = libraries.memory.liveAllocs;
        allocOwnedBitmap(libraries.guest.host, slot, 4);
        libraries.memory.failSize = 48;
        libraries.memory.failOnce = true;
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin) == FT_Err_Out_Of_Memory);
        REQUIRE(slot.format == FT_GLYPH_FORMAT_OUTLINE);
        REQUIRE(slot.bitmap.buffer == nullptr);
        REQUIRE((slot.internal->flags & FT_GLYPH_OWN_BITMAP) == 0);
        REQUIRE(libraries.memory.liveAllocs == liveBefore);
        for (int index = 0; index < failingOriginal.pointCount; ++index) {
            REQUIRE(failing.points[index].x == failingOriginal.points[index].x);
            REQUIRE(failing.points[index].y == failingOriginal.points[index].y);
        }
    }
    {
        std::vector<FT_Vector> points;
        std::vector<unsigned char> tags;
        std::vector<unsigned short> contours;
        for (unsigned index = 0; index < 2048; ++index) {
            points.push_back({0, 0});
            points.push_back({64, 0});
            points.push_back({64, 64});
            points.push_back({0, 64});
            tags.insert(tags.end(), 4, FT_CURVE_TAG_ON);
            contours.push_back(static_cast<unsigned short>(points.size() - 1));
        }
        const std::vector<FT_Vector> originalPoints = points;
        FT_GlyphSlot_InternalRec internal{};
        FT_GlyphSlotRec slot{};
        slot.internal = &internal;
        slot.library = libraries.guest.host;
        slot.format = FT_GLYPH_FORMAT_OUTLINE;
        slot.outline.n_points = static_cast<short>(points.size());
        slot.outline.n_contours = static_cast<short>(contours.size());
        slot.outline.points = points.data();
        slot.outline.tags = tags.data();
        slot.outline.contours = contours.data();
        const std::size_t liveBefore = libraries.memory.liveAllocs;
        allocOwnedBitmap(libraries.guest.host, slot, 4);
        const std::size_t allocsBefore = libraries.memory.allocCount;
        REQUIRE(renderer->clazz->render_glyph(renderer, &slot, FT_RENDER_MODE_NORMAL, &origin) == FT_Err_Invalid_Outline);
        REQUIRE(slot.format == FT_GLYPH_FORMAT_OUTLINE);
        REQUIRE(slot.bitmap.buffer == nullptr);
        REQUIRE((slot.internal->flags & FT_GLYPH_OWN_BITMAP) == 0);
        REQUIRE(libraries.memory.allocCount > allocsBefore);
        REQUIRE(libraries.memory.liveAllocs == liveBefore);
        for (std::size_t index = 0; index < originalPoints.size(); ++index) {
            REQUIRE(points[index].x == originalPoints[index].x);
            REQUIRE(points[index].y == originalPoints[index].y);
        }
    }
    REQUIRE(libraries.memory.broken == 0);
}

int main() {
    TestRecords();
    TestNullArguments();
    TestGuestSelection();
    TestRendering();
    TestRaster5Guard();
    TestRaster5OriginAndErrorCleanup();
    TestRaster5Limits();
    TestRaster5SpanEdges();
    TestSpanArithmetic();
    TestOutlineApiLimits();
    TestOutlineApiPitch();
    TestRaster5DirectFlag();
    TestRaster5SmallWidths();
    TestRaster5DirectOffset();
    TestRendererSetMode();
    TestGuestSetModePalette();
    TestCoordinateLimits();
    TestRasterPoolFailure();
    TestOutlineApiBeforeRender();
    TestRasterPoolReentrancy();
    TestSmoothDecompose();
    TestRealGlyphs();
    TestRaster5GrayPoolSplits();
    TestRaster5GrayEmptyBand();
    TestRendererSelection();
    TestFailurePaths();
    TestTransformAndCBox();
    TestLifecycle();
    TestEmptyOutline();
    return 0;
}
