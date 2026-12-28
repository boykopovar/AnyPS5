#include "prx/libSceFreeType/include/GuestSfntTables.hpp"
#include "FreeTypeFontFixture.hpp"
#include "Type1Fixture.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "FontFixture.hpp"
#include "Type1Fixture.hpp"
#include "prx/libSceFreeTypeOt/libSceFreeTypeOt.hpp"
#include "tests/CommandLineArgument.hpp"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include FT_OUTLINE_H
#include FT_STROKER_H
#include FT_GLYPH_H
#include <freetype/ftgxval.h>
#include <freetype/ftotval.h>
#include FT_DRIVER_H
#include FT_MODULE_H
#include FT_RENDER_H
#include FT_TRUETYPE_TABLES_H
#include FT_TYPE1_TABLES_H
#include FT_SYNTHESIS_H
#include FT_PFR_H
#include "prx/libc/include/general/AsmMacros.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

using FreeType::GuestOutline;
using FreeType::GuestOutlineFuncs;
using FreeType::GuestVector;

extern "C" {

#if ANYPS5_FREETYPE_BUNDLED
extern const FT_Module_Class gxv_module_class;
extern const FT_Module_Class otv_module_class;
#endif
int (APS5_VABI *FreeTypeOtValidatorSetjmpTarget)(std::uint64_t*) = nullptr;
[[gnu::returns_twice]] int APS5_VABI FreeTypeOtValidatorSetjmp(std::uint64_t* buffer);

}

asm(".text\n"
    APS5_ASM_FUNCTION("FreeTypeOtValidatorSetjmp")
    "    jmp *" APS5_ASM_SYMBOL("FreeTypeOtValidatorSetjmpTarget") "(%rip)\n"
    APS5_ASM_FUNCTION_END("FreeTypeOtValidatorSetjmp"));

namespace {

struct Exports {
    decltype(&FT_Sin_nid_postfix) sin;
    decltype(&FT_Tan_nid_postfix) tan;
    decltype(&FT_Vector_Unit_nid_postfix) vectorUnit;
    decltype(&FT_Outline_Get_Orientation_nid_postfix) orientation;
    decltype(&FT_Outline_Copy_nid_postfix) copy;
    decltype(&FT_Outline_Decompose_nid_postfix) decompose;
    decltype(&FT_Outline_Get_Bitmap_nid_postfix) outlineBitmap;
    decltype(&FT_Set_Renderer_nid_postfix) setRenderer;
};

using SetCoordinates = decltype(&FT_Set_Var_Design_Coordinates_nid_postfix);
struct VariationExports {
    SetCoordinates mmBlend;
    SetCoordinates mmDesign;
    SetCoordinates varBlend;
    SetCoordinates varDesign;
} variations;

void AttachMetrics(void* library, void* dependency, bool patched);

struct StrokerExports {
    decltype(&FT_Init_FreeType_nid_postfix) init;
    decltype(&FT_Done_FreeType_nid_postfix) finish;
    decltype(&sceFreeTypeOtStrokerNew_nid_no_patch) create;
    decltype(&sceFreeTypeOtStrokerDone_nid_no_patch) done;
    decltype(&sceFreeTypeOtStrokerSet_nid_no_patch) set;
    decltype(&sceFreeTypeOtStrokerParseOutline_nid_no_patch) parse;
    decltype(&sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch) borderCounts;
    decltype(&sceFreeTypeOtStrokerExportBorder_nid_no_patch) exportBorder;
};

Exports ot;
StrokerExports strokers;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libSceFreeTypeOt: %s\n", message);
    std::exit(1);
}

bool IsGuestFault(const std::exception& error) {
    return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
}

void ValidatorRun(decltype(&ft_validator_run_nid_postfix) run) {
    std::array<std::uint8_t, 120> validator;
    validator.fill(0xA5);
    const auto original = validator;
    Require(run(validator.data()) == -1, "validator run returns failure");
    Require(validator == original, "validator run leaves its argument unchanged");
    Require(run(nullptr) == -1, "validator run ignores a null argument");
    Require(run(reinterpret_cast<void*>(1)) == -1, "validator run ignores an inaccessible argument");
}

struct ForwardedExports {
    decltype(&FT_Init_FreeType_nid_postfix) init;
    decltype(&FT_Add_Default_Modules_nid_postfix) addDefaultModules;
    decltype(&FT_Done_FreeType_nid_postfix) finish;
    decltype(&FT_Library_Version_nid_postfix) version;
    decltype(&FT_New_Memory_Face_nid_postfix) newMemoryFace;
    decltype(&FT_New_Face_nid_postfix) newFace;
    decltype(&FT_Done_Face_nid_postfix) doneFace;
    decltype(&FT_Set_Pixel_Sizes_nid_postfix) pixelSizes;
    decltype(&FT_Request_Size_nid_postfix) requestSize;
    decltype(&FT_Load_Glyph_nid_postfix) load;
    decltype(&FT_Has_PS_Glyph_Names_nid_postfix) hasGlyphNames;
    decltype(&FT_Get_Glyph_nid_postfix) getGlyph;
    decltype(&FT_Glyph_Copy_nid_postfix) copyGlyph;
    decltype(&FT_Done_Glyph_nid_postfix) doneGlyph;
    decltype(&FT_Outline_New_nid_postfix) outlineNew;
    decltype(&FT_Outline_Done_nid_postfix) outlineDone;
    decltype(&FT_Outline_Render_nid_postfix) render;
    decltype(&FT_Property_Get_nid_postfix) propertyGet;
    decltype(&FT_Property_Set_nid_postfix) propertySet;
    decltype(&FT_QAlloc_nid_postfix) qalloc;
    decltype(&FT_Realloc_nid_postfix) realloc;
    decltype(&FT_QRealloc_nid_postfix) qrealloc;
    decltype(&FT_Get_Module_nid_postfix) getModule;
    decltype(&FT_Remove_Module_nid_postfix) removeModule;
    decltype(&FT_Open_Face_nid_postfix) open;
    decltype(&FT_GlyphSlot_Oblique_nid_postfix) oblique;
    decltype(&FT_GlyphSlot_Embolden_nid_postfix) embolden;
    decltype(&FT_Render_Glyph_nid_postfix) renderGlyph;
    decltype(&FT_ClassicKern_Validate_nid_postfix) validateClassicKern;
    decltype(&FT_ClassicKern_Free_nid_postfix) freeClassicKern;
    decltype(&FT_TrueTypeGX_Validate_nid_postfix) validateTrueTypeGx;
    decltype(&FT_TrueTypeGX_Free_nid_postfix) freeTrueTypeGx;
    decltype(&FT_OpenType_Validate_nid_postfix) validateOpenType;
    decltype(&FT_OpenType_Free_nid_postfix) freeOpenType;
};

ForwardedExports forwarded;

struct ValidatorFixture {
    const std::uint8_t* base;
    const std::uint8_t* limit;
    std::int32_t level;
    std::int32_t error;
    std::uint64_t jumpBuffer[12];
};

static_assert(offsetof(ValidatorFixture, error) == 20 && offsetof(ValidatorFixture, jumpBuffer) == 24);

void JumpWithValidatorError(decltype(&ft_validator_error_nid_postfix) report, ValidatorFixture& validator,
                            std::int32_t error) {
    const int result = FreeTypeOtValidatorSetjmp(validator.jumpBuffer);
    if (result == 0) {
        report(&validator, error);
        Require(false, "validator error must jump to the saved context");
    }
    Require(result == 1, "validator error resumes with value 1");
    Require(validator.error == error, "validator error stores the supplied error");
}

void ValidatorErrors(decltype(&ft_validator_error_nid_postfix) report) {
    const std::array<std::uint8_t, 4> table{};
    const auto* const end = table.data() + table.size();
    constexpr std::uint64_t canary = 0xa5a5a5a5a5a5a5a5ull;
    struct {
        std::uint64_t before;
        ValidatorFixture validator;
        std::uint64_t after;
    } fixture{canary, {table.data(), end, 2, 0, {}}, canary};

    for (const std::int32_t error : {7, -23, 0}) {
        fixture.validator.error = 42;
        JumpWithValidatorError(report, fixture.validator, error);
        Require(fixture.validator.base == table.data() && fixture.validator.limit == end &&
                fixture.validator.level == 2, "validator error preserves the table bounds and level");
        Require(fixture.before == canary && fixture.after == canary, "validator error preserves surrounding storage");
    }
    for (auto* bad : {static_cast<void*>(nullptr), reinterpret_cast<void*>(1)}) {
        bool faulted = false;
        try {
            report(bad, 3);
        } catch (const std::exception& error) {
            faulted = IsGuestFault(error);
        }
        Require(faulted, "validator error faults on an inaccessible record");
    }
}

void ValidatorErrorStoresBeforeFault(decltype(&ft_validator_error_nid_postfix) report) {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* base = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(base != nullptr, "allocate validator pages");
    DWORD previous = 0;
    Require(VirtualProtect(base + page, page, PAGE_NOACCESS, &previous) != 0, "protect the jump buffer page");
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* mapped = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "allocate validator pages");
    auto* base = static_cast<std::uint8_t*>(mapped);
    Require(mprotect(base + page, page, PROT_NONE) == 0, "protect the jump buffer page");
#endif
    auto* validator = reinterpret_cast<ValidatorFixture*>(base + page - offsetof(ValidatorFixture, jumpBuffer));
    validator->error = 0;
    bool faulted = false;
    try {
        report(validator, 9);
    } catch (const std::exception& error) {
        faulted = IsGuestFault(error);
    }
    Require(faulted && validator->error == 9, "validator error stores the error before reading the jump buffer");
#ifdef _WIN32
    VirtualFree(base, 0, MEM_RELEASE);
#else
    munmap(base, 2 * page);
#endif
}

void* APS5_VABI Allocate(FreeType::GuestMemoryRec* memory, std::int64_t size) {
    ++*static_cast<int*>(memory->user);
    void* block = std::malloc(static_cast<std::size_t>(size));
    if (block) std::memset(block, 0xA5, static_cast<std::size_t>(size));
    return block;
}

void APS5_VABI Release(FreeType::GuestMemoryRec*, void* block) { std::free(block); }

bool failReallocation = false;

void* APS5_VABI Resize(FreeType::GuestMemoryRec* memory, std::int64_t current, std::int64_t size, void* block) {
    ++*static_cast<int*>(memory->user);
    if (failReallocation) return nullptr;
    auto* grown = static_cast<unsigned char*>(std::realloc(block, static_cast<std::size_t>(size)));
    if (grown && size > current) std::memset(grown + current, 0xA5, static_cast<std::size_t>(size - current));
    return grown;
}

bool Filled(const void* block, std::int64_t from, std::int64_t to, unsigned char value) {
    const auto* bytes = static_cast<const unsigned char*>(block);
    return std::all_of(bytes + from, bytes + to, [value](unsigned char byte) { return byte == value; });
}

void Reallocations() {
    int calls = 0;
    FreeType::GuestMemoryRec memory{&calls, Allocate, Release, Resize};
    for (const bool cleared : {true, false}) {
        const auto resize = cleared ? forwarded.realloc : forwarded.qrealloc;
        calls = 0;
        void* block = std::malloc(16);
        std::memset(block, 0x11, 16);
        Require(resize(&memory, 16, 48, &block) == 0 && block && calls == 1, "grow allocation");
        Require(Filled(block, 0, 16, 0x11) && Filled(block, 16, 48, cleared ? 0 : 0xA5), "grown region");
        Require(resize(&memory, 48, 8, &block) == 0 && block && Filled(block, 0, 8, 0x11) && calls == 2, "shrink allocation");
        failReallocation = true;
        void* kept = block;
        Require(resize(&memory, 8, 64, &block) == FT_Err_Out_Of_Memory && block == kept && calls == 3, "failed growth keeps the block");
        failReallocation = false;
        Require(resize(&memory, -1, 8, &block) == FT_Err_Invalid_Argument && block == kept, "negative current size");
        Require(resize(&memory, 8, -1, &block) == FT_Err_Invalid_Argument && block == kept, "negative new size");
        Require(resize(&memory, 8, 0x80000000ll, &block) == FT_Err_Array_Too_Large && block == kept && calls == 3, "oversized allocation");
        Require(resize(&memory, 8, 0, &block) == 0 && block == nullptr && calls == 3, "release through zero size");
        Require(resize(&memory, 0, 0, &block) == 0 && block == nullptr, "zero size without a block");
        Require(resize(&memory, 0, 24, &block) == 0 && block && Filled(block, 0, 24, 0) && calls == 4, "empty current allocates cleared");
        Release(&memory, block);
    }
}

void Libraries() {
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize libraries");
    auto* renderer = forwarded.getModule(library, "smooth");
    auto* nativeRenderer = reinterpret_cast<FT_Renderer>(FT_Get_Module(native, "smooth"));
    Require(renderer != nullptr && nativeRenderer != nullptr, "find the smooth renderer");
    Require(ot.setRenderer(library, renderer, 0, nullptr) == FT_Set_Renderer(native, nativeRenderer, 0, nullptr),
            "select the smooth renderer");
    Require(FT_Get_Renderer(native, FT_GLYPH_FORMAT_OUTLINE) == nativeRenderer, "native renderer selected");
    Require(ot.setRenderer(library, nullptr, 0, nullptr) == FT_Set_Renderer(native, nullptr, 0, nullptr),
            "reject a missing renderer");
    for (FreeType::GuestLibrary* queried : {library, static_cast<FreeType::GuestLibrary*>(nullptr)}) {
        std::array<std::int32_t, 3> actual{-1, -1, -1};
        const std::array<std::int32_t, 3> expected = queried ? std::array<std::int32_t, 3>{2, 4, 11} : std::array<std::int32_t, 3>{};
        forwarded.version(queried, &actual[0], &actual[1], &actual[2]);
        Require(actual == expected, "library version");
        std::int32_t minor = -1;
        forwarded.version(queried, nullptr, &minor, nullptr);
        Require(minor == expected[1], "library minor version alone");
        std::int32_t shared = -1;
        forwarded.version(queried, &shared, &shared, &shared);
        Require(shared == expected[2], "library version into one output");
    }
    {
        std::array<std::int32_t, 3> untouched{-1, -1, -1};
        bool refused = false;
        try {
            forwarded.version(reinterpret_cast<FreeType::GuestLibrary*>(std::uintptr_t{1}), &untouched[0], &untouched[1], &untouched[2]);
        } catch (const std::invalid_argument& error) {
            refused = std::strcmp(error.what(), "FT_Library_Version: unreadable library") == 0;
        }
        Require(refused && untouched == std::array<std::int32_t, 3>{-1, -1, -1}, "library version of an unreadable library");
    }

    GuestOutline outline{1, 2, nullptr, nullptr, nullptr, 3};
    FT_Outline nativeOutline{1, 2, nullptr, nullptr, nullptr, 3};
    Require(forwarded.outlineNew(library, 9, 2, &outline) == 0 && FT_Outline_New(native, 9, 2, &nativeOutline) == 0, "new outline");
    Require(outline.n_points == 9 && outline.n_contours == 2 && outline.flags == nativeOutline.flags, "new outline counts");
    Require(outline.points && outline.tags && outline.contours, "new outline storage");
    for (unsigned index = 0; index < 9; ++index) Require(outline.points[index].x == 0 && outline.points[index].y == 0 && outline.tags[index] == 0, "new outline is zeroed");
    Require(outline.contours[0] == 0 && outline.contours[1] == 0, "new outline contours are zeroed");
    Require(forwarded.outlineDone(library, &outline) == FT_Outline_Done(native, &nativeOutline), "done outline");
    Require(outline.n_points == 0 && outline.n_contours == 0 && outline.flags == 0 && !outline.points && !outline.tags && !outline.contours, "done outline is empty");
    Require(forwarded.outlineNew(library, 3, 5, &outline) == FT_Outline_New(native, 3, 5, &nativeOutline), "outline with more contours than points");
    Require(forwarded.outlineNew(nullptr, 3, 1, &outline) == FT_Outline_New(nullptr, 3, 1, &nativeOutline), "new outline without library");
    Require(forwarded.outlineNew(library, 3, 1, nullptr) == FT_Outline_New(native, 3, 1, nullptr), "new outline without target");
    Require(forwarded.outlineDone(nullptr, &outline) == FT_Outline_Done(nullptr, &nativeOutline), "done outline without library");
    Require(forwarded.outlineDone(library, nullptr) == FT_Outline_Done(native, nullptr), "done null outline");

    std::vector<GuestVector> square{{64, 64}, {576, 64}, {576, 576}, {64, 576}};
    std::vector<FT_Vector> nativeSquare{{64, 64}, {576, 64}, {576, 576}, {64, 576}};
    std::vector<unsigned char> tags{1, 1, 1, 1};
    std::vector<std::uint16_t> contours{3};
    GuestOutline shape{1, 4, square.data(), tags.data(), contours.data(), 0};
    FT_Outline nativeShape{1, 4, nativeSquare.data(), tags.data(), contours.data(), 0};
    for (const bool mono : {false, true}) {
        const unsigned char mode = mono ? FT_PIXEL_MODE_MONO : FT_PIXEL_MODE_GRAY;
        const std::int32_t pitch = mono ? 2 : 12;
        std::vector<unsigned char> pixels(static_cast<std::size_t>(pitch) * 12, 0);
        std::vector<unsigned char> nativePixels = pixels;
        const FreeType::GuestBitmap bitmap{12, 12, pitch, pixels.data(), static_cast<std::uint16_t>(mono ? 2 : 256), mode, 0, nullptr};
        FT_Bitmap nativeBitmap{12, 12, pitch, nativePixels.data(), bitmap.num_grays, mode, 0, nullptr};
        FreeType::GuestRasterParams params{};
        params.target = &bitmap;
        params.flags = mono ? 0 : FT_RASTER_FLAG_AA;
        FT_Raster_Params nativeParams{};
        nativeParams.target = &nativeBitmap;
        nativeParams.flags = params.flags;
        Require(forwarded.render(library, &shape, &params) == FT_Outline_Render(native, &nativeShape, &nativeParams), "render result");
        Require(std::any_of(pixels.begin(), pixels.end(), [](unsigned char pixel) { return pixel != 0; }) && pixels == nativePixels, "rendered pixels");
        Require(params.source == &shape, "render source");
        std::fill(pixels.begin(), pixels.end(), 0);
        std::fill(nativePixels.begin(), nativePixels.end(), 0);
        Require(ot.outlineBitmap(library, &shape, &bitmap) == FT_Outline_Get_Bitmap(native, &nativeShape, &nativeBitmap),
                "outline bitmap result");
        Require(std::any_of(pixels.begin(), pixels.end(), [](unsigned char pixel) { return pixel != 0; }) &&
                pixels == nativePixels, "outline bitmap pixels");
    }
    Require(forwarded.render(nullptr, &shape, nullptr) == FT_Outline_Render(nullptr, &nativeShape, nullptr), "render without library");
    Require(forwarded.render(library, nullptr, nullptr) == FT_Outline_Render(native, nullptr, nullptr), "render without outline");

    std::uint32_t initial = 0;
    FT_UInt nativeInitial = 0;
    Require(forwarded.propertyGet(library, "truetype", "interpreter-version", &initial) == 0, "get interpreter version");
    Require(initial == TT_INTERPRETER_VERSION_35, "a new library uses the classic TrueType interpreter");
    for (const std::uint32_t requested : {35u, 36u, initial}) {
        const FT_UInt nativeRequested = requested;
        std::uint32_t version = 0;
        FT_UInt nativeVersion = 0;
        Require(forwarded.propertySet(library, "truetype", "interpreter-version", &requested) ==
                FT_Property_Set(native, "truetype", "interpreter-version", &nativeRequested), "set interpreter version");
        Require(forwarded.propertyGet(library, "truetype", "interpreter-version", &version) == 0 &&
                FT_Property_Get(native, "truetype", "interpreter-version", &nativeVersion) == 0 && version == nativeVersion, "interpreter version after set");
        Require(requested == 36u || version == requested, "interpreter version value");
    }
    Require(forwarded.propertyGet(nullptr, "truetype", "interpreter-version", &initial) == FT_Property_Get(nullptr, "truetype", "interpreter-version", &nativeInitial), "get property without library");
    Require(forwarded.propertyGet(library, "truetype", "interpreter-version", nullptr) == FT_Property_Get(native, "truetype", "interpreter-version", nullptr), "get property without value");
    Require(forwarded.propertySet(library, "truetype", "missing", &initial) == FT_Property_Set(native, "truetype", "missing", &nativeInitial), "set missing property");

    int allocations = 0;
    FreeType::GuestMemoryRec memory{&allocations, Allocate, Release, nullptr};
    void* block = reinterpret_cast<void*>(1);
    Require(forwarded.qalloc(&memory, 48, &block) == 0 && block && allocations == 1, "quick allocation");
    Require(std::all_of(static_cast<unsigned char*>(block), static_cast<unsigned char*>(block) + 48, [](unsigned char byte) { return byte == 0xA5; }), "quick allocation is not cleared");
    Release(&memory, block);
    block = reinterpret_cast<void*>(1);
    Require(forwarded.qalloc(&memory, 0, &block) == 0 && block == nullptr, "empty quick allocation");
    block = reinterpret_cast<void*>(1);
    Require(forwarded.qalloc(&memory, -1, &block) == FT_Err_Invalid_Argument && block == nullptr && allocations == 1, "negative quick allocation");

    Require(forwarded.removeModule(library, nullptr) == FT_Remove_Module(native, nullptr), "remove null module");
    Require(forwarded.removeModule(nullptr, nullptr) == FT_Remove_Module(nullptr, nullptr), "remove module without library");
    void* module = forwarded.getModule(library, "truetype");
    FT_Module nativeModule = FT_Get_Module(native, "truetype");
    Require(module && nativeModule, "truetype module");
    Require(forwarded.removeModule(library, module) == FT_Remove_Module(native, nativeModule), "remove truetype module");
    Require(forwarded.getModule(library, "truetype") == nullptr && FT_Get_Module(native, "truetype") == nullptr, "truetype module removed");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release libraries");
}

std::vector<unsigned char> InstructedGlyphFont() {
    const std::vector<unsigned char> instructions{0x01, 0xB0, 0x02, 0x2F};
    std::vector<unsigned char> glyf = FontFixture::Words({1, 0, 0, 550, 700, 3, static_cast<int>(instructions.size())});
    glyf.insert(glyf.end(), instructions.begin(), instructions.end());
    glyf.insert(glyf.end(), {1, 1, 1, 1});
    const std::vector<unsigned char> coordinates = FontFixture::Words({0, 0, 550, 0, 0, 700, 0, -700});
    glyf.insert(glyf.end(), coordinates.begin(), coordinates.end());
    return FontFixture::BuildFont(2, {{"fpgm", {0xB0, 0x00, 0x21}},
                                      {"glyf", glyf},
                                      {"loca", FontFixture::Words({0, 0, static_cast<int>(glyf.size() / 2)})},
                                      {"maxp", FontFixture::Words({1, 0, 2, 4, 1, 0, 0, 2, 0, 0, 0, 0, 8, static_cast<int>(instructions.size()), 0, 0})}});
}

void InstructedGlyph(FreeType::GuestLibrary* library, FT_Library classic, const std::vector<unsigned char>& bytes) {
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph,
            "open instructed face");
    Require(FT_New_Memory_Face(classic, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0, "open instructed oracle face");
    Require(forwarded.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "instructed pixel sizes");
    const std::array<std::int64_t, 8> rounded{0, 0, 0, 806, 640, 806, 634, 0};
    for (const std::int32_t flags : {FT_LOAD_DEFAULT, FT_LOAD_TARGET_LCD}) {
        Require(forwarded.load(face, 1, flags) == 0 && FT_Load_Glyph(oracle, 1, flags) == 0, "load instructed glyph");
        const GuestOutline& outline = face->glyph->outline;
        Require(outline.n_points == 4, "instructed glyph points");
        for (unsigned index = 0; index < 4; ++index) {
            Require(outline.points[index].x == rounded[index * 2] && outline.points[index].y == rounded[index * 2 + 1],
                    "MDAP rounds the x coordinate as the FreeType 2.4.11 interpreter does");
        }
        const FreeType::GuestGlyphMetrics& metrics = face->glyph->metrics;
        const FT_Glyph_Metrics& expected = oracle->glyph->metrics;
        Require(metrics.width == expected.width && metrics.height == expected.height && metrics.horiBearingX == expected.horiBearingX &&
                metrics.horiBearingY == expected.horiBearingY && metrics.horiAdvance == expected.horiAdvance &&
                face->glyph->advance.x == oracle->glyph->advance.x, "instructed glyph metrics");
    }
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release instructed faces");
}

void ClassicInterpreter() {
    const std::vector<unsigned char> bytes = InstructedGlyphFont();
    FreeType::GuestLibrary* library = nullptr;
    FT_Library classic = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&classic) == 0, "initialize interpreter libraries");
    const FT_UInt version = TT_INTERPRETER_VERSION_35;
    Require(FT_Property_Set(classic, "truetype", "interpreter-version", &version) == 0, "select the classic oracle interpreter");
    InstructedGlyph(library, classic, bytes);
    void* truetype = forwarded.getModule(library, "truetype");
    Require(truetype && forwarded.removeModule(library, truetype) == 0 && !forwarded.getModule(library, "truetype"), "remove the truetype driver");
    forwarded.addDefaultModules(library);
    forwarded.addDefaultModules(nullptr);
    std::uint32_t restored = 0;
    Require(forwarded.propertyGet(library, "truetype", "interpreter-version", &restored) == 0 && restored == TT_INTERPRETER_VERSION_35,
            "default modules use the classic TrueType interpreter");
    InstructedGlyph(library, classic, bytes);
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(classic) == 0, "release interpreter libraries");
}

std::vector<unsigned char> StemGlyphFont(int instructionSize, const std::vector<unsigned char>& fontProgram) {
    const auto glyph = FontFixture::Words({1, 0, 0, 474, 703, 11, 0, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101, 0x0101,
                                           0, 0, 88, 0, 298, 0, 88, 0, -88, 0, -298, 0,
                                           0, 703, 0, -312, 0, 312, 0, -703, 0, 311, 0, -311});
    std::map<std::string, std::vector<unsigned char>> tables{
        {"cmap", FontFixture::Words({0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, 'H', 0xFFFF, 0, 'H', 0xFFFF, 1 - 'H', 1, 0, 0})},
        {"glyf", glyph},
        {"loca", FontFixture::Words({0, 0, static_cast<int>(glyph.size() / 2)})},
        {"maxp", FontFixture::Words({1, 0, 2, 12, 1, 0, 0, 2, 0, 0, 0, 0, 8, instructionSize, 0, 0})}};
    if (!fontProgram.empty()) tables["fpgm"] = fontProgram;
    return FontFixture::BuildFont(2, tables);
}

void AutohintSelection(decltype(&FT_Load_Glyph_nid_postfix) loadGlyph, decltype(&FT_Load_Char_nid_postfix) loadChar) {
    FreeType::GuestLibrary* library = nullptr;
    Require(forwarded.init(&library) == 0 && library, "initialize autohint library");
    const auto open = [&](const std::vector<unsigned char>& bytes) {
        FreeType::GuestFaceRec* face = nullptr;
        Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face &&
                    forwarded.pixelSizes(face, 0, 16) == 0,
                "open autohint face");
        return face;
    };
    const auto points = [](const FreeType::GuestFaceRec* face) {
        std::vector<std::pair<std::int64_t, std::int64_t>> result;
        const GuestOutline& outline = face->glyph->outline;
        for (int index = 0; index < static_cast<int>(outline.n_points); ++index) result.emplace_back(outline.points[index].x, outline.points[index].y);
        return result;
    };

    const auto nativeBytes = StemGlyphFont(46, {});
    FreeType::GuestFaceRec* face = open(nativeBytes);
    for (const bool character : {false, true}) {
        Require((character ? loadChar(face, 'H', FT_LOAD_DEFAULT) : loadGlyph(face, 1, FT_LOAD_DEFAULT)) == 0, "load a glyph of a font with glyph programs");
        const auto actual = points(face);
        Require(face->glyph->metrics.width == 512 && face->glyph->metrics.height == 768 && face->glyph->lsb_delta == 0 && actual.size() == 12 &&
                    actual[1] == std::pair<std::int64_t, std::int64_t>{0, 720},
                "a font whose maxp allows glyph programs is not autohinted, as in FreeType 2.4.11");
    }
    Require(loadGlyph(face, 1, FT_LOAD_FORCE_AUTOHINT) == 0 && points(face)[1] != (std::pair<std::int64_t, std::int64_t>{0, 720}),
            "autohinting can still be forced");
    Require(forwarded.doneFace(face) == 0, "release font with glyph programs");

    const auto autohintedBytes = StemGlyphFont(0, {0xB0, 0x00, 0x21});
    face = open(autohintedBytes);
    Require(loadGlyph(face, 1, FT_LOAD_FORCE_AUTOHINT) == 0, "force autohinting");
    const auto forced = points(face);
    Require(loadGlyph(face, 1, FT_LOAD_NO_AUTOHINT) == 0 && points(face) != forced, "autohinting moves the points");
    Require(loadGlyph(face, 1, FT_LOAD_DEFAULT) == 0 && points(face) == forced,
            "a font whose maxp allows no glyph programs is autohinted despite its fpgm table, as in FreeType 2.4.11");
    Require(loadChar(face, 'H', FT_LOAD_DEFAULT) == 0 && points(face) == forced, "FT_Load_Char autohints as FT_Load_Glyph does");
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release autohint library");
}

void Glyphs() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize glyph libraries");
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph, "open memory face");
    Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0, "open oracle face");
    Require(forwarded.hasGlyphNames(face) == FT_Has_PS_Glyph_Names(oracle), "PostScript glyph names");
    Require(forwarded.hasGlyphNames(nullptr) == FT_Has_PS_Glyph_Names(nullptr), "PostScript glyph names without face");
    Require(forwarded.pixelSizes(face, 18, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 18, 18) == 0, "pixel sizes");
    Require(forwarded.load(face, 1, FT_LOAD_NO_HINTING) == 0 && FT_Load_Glyph(oracle, 1, FT_LOAD_NO_HINTING) == 0, "load glyph");
    Require(oracle->glyph->outline.n_points > 0, "glyph has an outline");

    FreeType::GuestGlyphRec* glyph = nullptr;
    FT_Glyph nativeGlyph = nullptr;
    Require(forwarded.getGlyph(face->glyph, &glyph) == 0 && glyph && FT_Get_Glyph(oracle->glyph, &nativeGlyph) == 0, "get glyph");
    FreeType::GuestGlyphRec* copy = glyph;
    FT_Glyph nativeCopy = nativeGlyph;
    Require(forwarded.copyGlyph(nullptr, &copy) == FT_Glyph_Copy(nullptr, &nativeCopy) && copy == glyph, "copy null glyph");
    Require(forwarded.copyGlyph(glyph, nullptr) == FT_Glyph_Copy(nativeGlyph, nullptr), "copy glyph without target");
    Require(forwarded.copyGlyph(glyph, &copy) == 0 && copy && copy != glyph && FT_Glyph_Copy(nativeGlyph, &nativeCopy) == 0, "copy glyph");
    Require(copy->library == glyph->library && copy->clazz == glyph->clazz && copy->format == static_cast<std::uint32_t>(nativeCopy->format), "copied glyph header");
    Require(copy->advance.x == nativeCopy->advance.x && copy->advance.y == nativeCopy->advance.y, "copied advance");
    const GuestOutline& source = reinterpret_cast<FreeType::GuestOutlineGlyphRec*>(glyph)->outline;
    const GuestOutline& actual = reinterpret_cast<FreeType::GuestOutlineGlyphRec*>(copy)->outline;
    const FT_Outline& expected = reinterpret_cast<FT_OutlineGlyph>(nativeCopy)->outline;
    Require(actual.n_points == expected.n_points && actual.n_contours == expected.n_contours && actual.flags == expected.flags, "copied outline size");
    Require(actual.points != source.points && actual.tags != source.tags && actual.contours != source.contours, "copied outline storage");
    forwarded.doneGlyph(glyph);
    FT_Done_Glyph(nativeGlyph);
    for (unsigned index = 0; index < actual.n_points; ++index) {
        Require(actual.points[index].x == expected.points[index].x && actual.points[index].y == expected.points[index].y, "copied outline points");
        Require(actual.tags[index] == static_cast<unsigned char>(expected.tags[index]), "copied outline tags");
    }
    for (unsigned index = 0; index < actual.n_contours; ++index) Require(actual.contours[index] == expected.contours[index], "copied outline contours");
    forwarded.doneGlyph(copy);
    FT_Done_Glyph(nativeCopy);
    forwarded.doneGlyph(nullptr);

    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release glyph libraries");
}

struct TrueTypeSizeExports {
    decltype(&FT_Set_Pixel_Sizes_nid_postfix) pixelSizes;
    decltype(&FT_Set_Char_Size_nid_postfix) charSize;
    decltype(&FT_Request_Size_nid_postfix) requestSize;
    decltype(&FT_Activate_Size_nid_postfix) activateSize;
} sizeExports;

std::vector<unsigned char> WithoutIntegerPpem(std::vector<unsigned char> font) {
    for (std::size_t record = 12; record < 12 + 16 * std::size_t{font[5]}; record += 16) {
        if (std::memcmp(font.data() + record, "head", 4) != 0) continue;
        const std::size_t start = (std::size_t{font[record + 8]} << 24) | (std::size_t{font[record + 9]} << 16) |
                                  (std::size_t{font[record + 10]} << 8) | font[record + 11];
        font[start + 17] &= static_cast<unsigned char>(~8u);
        return font;
    }
    Require(false, "size fixture has a head table");
    return font;
}

void TrueTypeSizes() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    const std::vector<unsigned char> plainBytes = WithoutIntegerPpem(bytes);
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FreeType::GuestFaceRec* plain = nullptr;
    Require(forwarded.init(&library) == 0 && forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 &&
                forwarded.newMemoryFace(library, plainBytes.data(), static_cast<std::int64_t>(plainBytes.size()), 0, &plain) == 0 && face &&
                face->size && plain && plain->size,
            "open TrueType size faces");
    const auto metrics = [](const FreeType::GuestFaceRec* target, const std::array<std::int64_t, 8>& expected) {
        const auto& actual = target->size->metrics;
        return std::array<std::int64_t, 8>{actual.x_ppem, actual.y_ppem, actual.x_scale, actual.y_scale, actual.ascender, actual.descender,
                                           actual.height, actual.max_advance} == expected;
    };
    Require(sizeExports.pixelSizes(face, 18, 18) == 0 && metrics(face, {18, 18, 75497, 75497, 896, -256, 1152, 832}),
            "FT_Set_Pixel_Sizes rounds the TrueType ascender to the nearest pixel");
    Require(sizeExports.pixelSizes(face, 0, 17) == 0 && metrics(face, {17, 17, 71303, 71303, 896, -192, 1088, 768}),
            "FT_Set_Pixel_Sizes rounds the TrueType descender to the nearest pixel");
    Require(sizeExports.charSize(face, 0, 640, 96, 96) == 0 && metrics(face, {13, 13, 54526, 54526, 640, -192, 832, 576}),
            "FT_Set_Char_Size scales a TrueType size by its integer ppem");
    Require(sizeExports.charSize(face, 768, 576, 96, 0) == 0 && metrics(face, {16, 12, 67109, 50332, 640, -128, 768, 704}),
            "FT_Set_Char_Size rounds each direction of a TrueType size");
    Require(sizeExports.activateSize(face->size) == 0 && metrics(face, {16, 12, 67109, 50332, 640, -128, 768, 704}),
            "the native size keeps the rounded TrueType metrics");
    const FreeType::GuestSizeRequestRec realDimensions{FT_SIZE_REQUEST_TYPE_REAL_DIM, 0, 1100, 96, 96};
    Require(sizeExports.requestSize(face, &realDimensions) == 0 && metrics(face, {23, 23, 96469, 96469, 1152, -320, 1472, 1024}),
            "FT_Request_Size rounds a real-dimension TrueType request");
    const FreeType::GuestSizeRequestRec scales{FT_SIZE_REQUEST_TYPE_SCALES, 50000, 60000, 0, 0};
    Require(sizeExports.requestSize(face, &scales) == 0 && metrics(face, {12, 14, 50332, 58720, 704, -192, 896, 512}),
            "FT_Request_Size rounds requested TrueType scales");
    Require(sizeExports.pixelSizes(plain, 18, 18) == 0 && metrics(plain, {18, 18, 75497, 75497, 960, -256, 1152, 832}),
            "a TrueType font without integer ppem scaling keeps the requested metrics");
    Require(sizeExports.pixelSizes(nullptr, 18, 18) == FT_Err_Invalid_Face_Handle && sizeExports.charSize(nullptr, 0, 640, 96, 96) == FT_Err_Invalid_Face_Handle &&
                sizeExports.requestSize(face, nullptr) == FT_Err_Invalid_Argument && metrics(face, {12, 14, 50332, 58720, 704, -192, 896, 512}),
            "rejected size requests change nothing");
    Require(forwarded.doneFace(plain) == 0 && forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release TrueType size faces");
}

void ClassicKern() {
    const auto kern = FontFixture::Words({0, 1, 0, 20, 1, 1, 6, 0, 0, 1, 2, -25});
    const std::vector<unsigned char> kernBytes = FontFixture::BuildFont(3, {{"kern", kern}});
    const std::vector<unsigned char> invalidBytes = FontFixture::BuildFont(3, {{"kern", {0}}});
    const std::vector<unsigned char> missingBytes = FontFixture::BuildFont(3, {});
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize classic kern libraries");
#if ANYPS5_FREETYPE_BUNDLED
    if (FT_Get_Module(native, "gxvalid") == nullptr) Require(FT_Add_Module(native, &gxv_module_class) == 0, "add the gxvalid module to the oracle library");
#endif
    const bool hasGx = FT_Get_Module(native, "gxvalid") != nullptr;
    const auto check = [&](const std::vector<unsigned char>& bytes, int expectedError, const std::vector<unsigned char>* expected) {
        FreeType::GuestFaceRec* face = nullptr;
        FT_Face oracle = nullptr;
        Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face, "open classic kern guest face");
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && oracle, "open classic kern oracle face");
        for (const std::uint32_t flags : {0u, static_cast<std::uint32_t>(FT_VALIDATE_MS), static_cast<std::uint32_t>(FT_VALIDATE_CKERN)}) {
            const unsigned char* actual = reinterpret_cast<const unsigned char*>(1);
            const unsigned char* nativeTable = nullptr;
            const int result = forwarded.validateClassicKern(face, flags, &actual);
            Require(result == FT_ClassicKern_Validate(oracle, flags, &nativeTable), "classic kern validation disagrees with the host");
            const int expectedResult = hasGx ? expectedError : FT_Err_Unimplemented_Feature;
            Require(expectedResult < 0 ? result != 0 : result == expectedResult, "classic kern validation returned an unexpected error");
            if (result == 0) {
                Require((actual == nullptr) == (nativeTable == nullptr), "classic kern table presence disagrees with the host");
                if (actual) {
                    Require(expected && std::memcmp(actual, expected->data(), expected->size()) == 0, "classic kern table differs from the fixture table");
                    Require(std::memcmp(actual, nativeTable, expected->size()) == 0, "classic kern table differs from the host table");
                }
            } else {
                Require(actual == nullptr, "a failed classic kern validation did not publish a null table");
            }
            forwarded.freeClassicKern(face, actual);
            FT_ClassicKern_Free(oracle, nativeTable);
        }
        Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "close classic kern faces");
    };
    check(missingBytes, 0, nullptr);
    check(kernBytes, 0, &kern);
    check(invalidBytes, -1, nullptr);
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release classic kern libraries");
}

void TrueTypeGxValidation() {
    const std::map<std::string, std::vector<unsigned char>> layout{
        {"feat", FontFixture::Words({1, 0, 0, 0, 0, 0})}, {"prop", FontFixture::Words({1, 0, 0, 0})}, {"trak", FontFixture::Words({1, 0, 0, 0, 0, 0})}};
    auto malformed = layout;
    malformed["trak"] = FontFixture::Words({1, 0, 1, 0, 0, 0});
    const std::array<std::pair<std::size_t, const char*>, 3> indexes{{{FT_VALIDATE_feat_INDEX, "feat"}, {FT_VALIDATE_trak_INDEX, "trak"}, {FT_VALIDATE_prop_INDEX, "prop"}}};
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize TrueTypeGX validation libraries");
#if ANYPS5_FREETYPE_BUNDLED
    if (FT_Get_Module(native, "gxvalid") == nullptr) Require(FT_Add_Module(native, &gxv_module_class) == 0, "add the gxvalid module to the TrueTypeGX oracle library");
#endif
    const bool hasGx = FT_Get_Module(native, "gxvalid") != nullptr;
    const auto unset = reinterpret_cast<const unsigned char*>(1);
    const auto check = [&](const std::map<std::string, std::vector<unsigned char>>& tables, int expectedError) {
        const std::vector<unsigned char> bytes = FontFixture::BuildFont(3, tables);
        FreeType::GuestFaceRec* face = nullptr;
        FT_Face oracle = nullptr;
        Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face, "open TrueTypeGX guest face");
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && oracle, "open TrueTypeGX oracle face");
        Require(forwarded.validateTrueTypeGx(face, FT_VALIDATE_GX, nullptr, FT_VALIDATE_GX_LENGTH) == FT_TrueTypeGX_Validate(oracle, FT_VALIDATE_GX, nullptr, FT_VALIDATE_GX_LENGTH),
                "a TrueTypeGX validation without a table array was not rejected like the host");
        for (const std::uint32_t flags : {static_cast<std::uint32_t>(FT_VALIDATE_GX), static_cast<std::uint32_t>(FT_VALIDATE_trak), 0u}) {
            for (const std::uint32_t length : {0u, 8u, static_cast<std::uint32_t>(FT_VALIDATE_GX_LENGTH), static_cast<std::uint32_t>(FT_VALIDATE_GX_LENGTH + 2)}) {
                std::array<const unsigned char*, FT_VALIDATE_GX_LENGTH + 3> actual{};
                std::array<FT_Bytes, FT_VALIDATE_GX_LENGTH + 3> expected{};
                actual.fill(unset);
                expected.fill(unset);
                const int result = forwarded.validateTrueTypeGx(face, flags, actual.data(), length);
                Require(result == FT_TrueTypeGX_Validate(oracle, flags, expected.data(), length), "TrueTypeGX validation disagrees with the host");
                const int expectedResult = !hasGx ? FT_Err_Unimplemented_Feature : (flags & FT_VALIDATE_trak) && length > FT_VALIDATE_trak_INDEX ? expectedError : 0;
                Require(expectedResult < 0 ? result != 0 : result == expectedResult, "TrueTypeGX validation returned an unexpected error");
                for (std::size_t index = 0; index < actual.size(); ++index) {
                    Require((actual[index] == unset) == (expected[index] == unset) && (actual[index] == nullptr) == (expected[index] == nullptr),
                            "TrueTypeGX table slot disagrees with the host");
                    Require((actual[index] == unset) == (!hasGx || index >= length), "TrueTypeGX validation wrote the wrong table slots");
                    if (actual[index] == unset || actual[index] == nullptr) continue;
                    const auto found = std::find_if(indexes.begin(), indexes.end(), [&](const auto& entry) { return entry.first == index; });
                    Require(result == 0 && found != indexes.end(), "TrueTypeGX validation returned an unexpected table");
                    const auto& table = tables.at(found->second);
                    Require(std::memcmp(actual[index], table.data(), table.size()) == 0 && std::memcmp(actual[index], expected[index], table.size()) == 0,
                            "TrueTypeGX table differs from the fixture or the host");
                    forwarded.freeTrueTypeGx(face, actual[index]);
                    FT_TrueTypeGX_Free(oracle, expected[index]);
                }
            }
        }
        if (hasGx) {
            bool faulted = false;
            try {
                forwarded.validateTrueTypeGx(face, FT_VALIDATE_GX, reinterpret_cast<const std::uint8_t**>(1), 2);
            } catch (const std::exception& error) {
                faulted = IsGuestFault(error);
            }
            Require(faulted, "TrueTypeGX validation did not fault on an inaccessible table array");
        }
        Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "close TrueTypeGX faces");
    };
    check({}, 0);
    check(layout, 0);
    check(malformed, -1);
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release TrueTypeGX validation libraries");
}

void OpenTypeValidation() {
    const auto script = FontFixture::Words({1, 0, 10, 12, 14, 0, 0, 0});
    const std::map<std::string, std::vector<unsigned char>> layout{{"BASE", FontFixture::Words({1, 0, 0, 0})}, {"GDEF", FontFixture::Words({1, 0, 0, 0, 0, 0})},
                                                                   {"GPOS", script}, {"GSUB", script}, {"JSTF", FontFixture::Words({1, 0, 0})}};
    auto malformed = layout;
    malformed["GSUB"] = FontFixture::Words({2, 0, 10, 12, 14, 0, 0, 0});
    const std::array<const char*, 5> tags{"BASE", "GDEF", "GPOS", "GSUB", "JSTF"};
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize OpenType validation libraries");
#if ANYPS5_FREETYPE_BUNDLED
    if (FT_Get_Module(native, "otvalid") == nullptr) Require(FT_Add_Module(native, &otv_module_class) == 0, "add the otvalid module to the OpenType oracle library");
#endif
    const bool hasOt = FT_Get_Module(native, "otvalid") != nullptr;
    const auto unset = reinterpret_cast<const unsigned char*>(1);
    const auto check = [&](const std::map<std::string, std::vector<unsigned char>>& tables, int expectedError) {
        const std::vector<unsigned char> bytes = FontFixture::BuildFont(3, tables);
        FreeType::GuestFaceRec* face = nullptr;
        FT_Face oracle = nullptr;
        Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face, "open OpenType guest face");
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && oracle, "open OpenType oracle face");
        for (const std::uint32_t flags : {static_cast<std::uint32_t>(FT_VALIDATE_OT), static_cast<std::uint32_t>(FT_VALIDATE_GSUB | FT_VALIDATE_JSTF), 0u}) {
            for (std::size_t missing = 0; missing <= tags.size(); ++missing) {
                std::array<const unsigned char*, 5> actual{};
                std::array<FT_Bytes, 5> expected{};
                actual.fill(unset);
                expected.fill(unset);
                const auto slot = [&](auto& outputs, std::size_t index) { return index == missing ? nullptr : &outputs[index]; };
                const int result = forwarded.validateOpenType(face, flags, slot(actual, 0), slot(actual, 1), slot(actual, 2), slot(actual, 3), slot(actual, 4));
                Require(result == FT_OpenType_Validate(oracle, flags, slot(expected, 0), slot(expected, 1), slot(expected, 2), slot(expected, 3), slot(expected, 4)),
                        "OpenType validation disagrees with the host");
                const int expectedResult = missing < tags.size() ? FT_Err_Invalid_Argument
                                           : !hasOt                ? FT_Err_Unimplemented_Feature
                                           : (flags & FT_VALIDATE_GSUB) ? expectedError
                                                                        : 0;
                Require(expectedResult < 0 ? result != 0 : result == expectedResult, "OpenType validation returned an unexpected error");
                for (std::size_t index = 0; index < tags.size(); ++index) {
                    Require((actual[index] == unset) == (expected[index] == unset) && (actual[index] == nullptr) == (expected[index] == nullptr),
                            "OpenType table output disagrees with the host");
                    Require((actual[index] == unset) == (result != 0), "OpenType validation wrote the wrong outputs");
                    const bool loaded = result == 0 && (flags & (FT_VALIDATE_BASE << index)) && tables.count(tags[index]) != 0;
                    Require((actual[index] != nullptr && actual[index] != unset) == loaded, "OpenType validation returned an unexpected table");
                    if (!loaded) continue;
                    const auto& table = tables.at(tags[index]);
                    Require(std::memcmp(actual[index], table.data(), table.size()) == 0 && std::memcmp(actual[index], expected[index], table.size()) == 0,
                            "OpenType table differs from the fixture or the host");
                    forwarded.freeOpenType(face, actual[index]);
                    FT_OpenType_Free(oracle, expected[index]);
                }
            }
        }
        if (hasOt) {
            std::array<const unsigned char*, 4> outputs{};
            bool faulted = false;
            try {
                forwarded.validateOpenType(face, FT_VALIDATE_BASE, &outputs[0], &outputs[1], &outputs[2], &outputs[3], reinterpret_cast<const std::uint8_t**>(1));
            } catch (const std::exception& error) {
                faulted = IsGuestFault(error);
            }
            Require(faulted, "OpenType validation did not fault on an inaccessible output");
        }
        Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "close OpenType faces");
    };
    check({}, 0);
    check(layout, 0);
    check(malformed, -1);
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release OpenType validation libraries");
}

const std::filesystem::path& GuestAppRoot() {
    static const std::filesystem::path root = [] {
        const auto path = std::filesystem::temp_directory_path() / ("anyps5-freetype-ot-app-" + std::to_string(std::random_device{}()));
        Require(std::filesystem::create_directories(path / "app0"), "create the guest app0 directory");
        return path;
    }();
    return root;
}

std::vector<unsigned char> TypographicMetricsFont() {
    return FontFixture::BuildFont(1, {{"OS/2", FontFixture::Words({0, 500, 400, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                                                   0xC0, 0x20, 0x7E, 900, -300, 100, 1100, 300})}});
}

void RequireHorizontalHeaderMetrics(FreeType::GuestFaceRec* face, const char* message) {
    Require(face && face->ascender == 800 && face->descender == -200 && face->height == 1000 && face->max_advance_height == 1000, message);
    Require(forwarded.pixelSizes(face, 0, 18) == 0 && face->size->metrics.ascender == 960 && face->size->metrics.descender == -256 &&
                face->size->metrics.height == 1152,
            "size metrics scale the hhea line metrics as FreeType 2.4.11 does");
    Require(forwarded.doneFace(face) == 0, "release line metrics face");
}

void LineMetrics() {
    const auto bytes = TypographicMetricsFont();
    FT_Library native = nullptr;
    FT_Face oracle = nullptr;
    Require(FT_Init_FreeType(&native) == 0 && FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
            "open line metrics oracle");
    Require(oracle->ascender == 900 && oracle->descender == -300 && oracle->height == 1300, "the bundled FreeType reads the typographic line metrics");
    Require(FT_Done_Face(oracle) == 0 && FT_Done_FreeType(native) == 0, "release line metrics oracle");

    FreeType::GuestLibrary* library = nullptr;
    Require(forwarded.init(&library) == 0 && library, "initialize line metrics library");
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0, "open line metrics memory face");
    RequireHorizontalHeaderMetrics(face, "FT_New_Memory_Face keeps the hhea line metrics of a USE_TYPO_METRICS font as FreeType 2.4.11 does");

    FreeType::GuestOpenArgs args{};
    args.flags = FT_OPEN_MEMORY;
    args.memory_base = bytes.data();
    args.memory_size = static_cast<std::int64_t>(bytes.size());
    face = nullptr;
    Require(forwarded.open(library, &args, 0, &face) == 0, "open line metrics face through FT_Open_Face");
    RequireHorizontalHeaderMetrics(face, "FT_Open_Face keeps the hhea line metrics of a USE_TYPO_METRICS font as FreeType 2.4.11 does");

    const auto& root = GuestAppRoot();
    const auto path = root / "app0" / "typo.ttf";
    {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        Require(static_cast<bool>(file), "write line metrics font");
    }
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    face = nullptr;
    const int error = forwarded.newFace(library, "/app0/typo.ttf", 0, &face);
    std::filesystem::current_path(previous);
    Require(std::filesystem::remove(path), "remove line metrics font");
    Require(error == 0, "open line metrics face through FT_New_Face");
    RequireHorizontalHeaderMetrics(face, "FT_New_Face keeps the hhea line metrics of a USE_TYPO_METRICS font as FreeType 2.4.11 does");
    Require(forwarded.finish(library) == 0, "release line metrics library");
}

void VerticalAdvances(decltype(&FT_Get_Advance_nid_postfix) getAdvance, decltype(&FT_Get_Advances_nid_postfix) getAdvances) {
    const auto bytes = TypographicMetricsFont();
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.init(&library) == 0 &&
                forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 &&
                forwarded.pixelSizes(face, 0, 18) == 0,
            "open vertical advance face");
    const std::pair<std::int32_t, std::int64_t> cases[]{{FT_LOAD_NO_SCALE | FT_LOAD_VERTICAL_LAYOUT, 1000},
                                                        {FT_LOAD_NO_HINTING | FT_LOAD_VERTICAL_LAYOUT, 1179641},
                                                        {FT_LOAD_TARGET_LIGHT | FT_LOAD_VERTICAL_LAYOUT, 1179641},
                                                        {FT_LOAD_VERTICAL_LAYOUT, 1441792},
                                                        {FT_LOAD_NO_SCALE, 500}};
    for (const auto& [flags, expected] : cases) {
        std::int64_t one = -1;
        std::int64_t many = -1;
        Require(getAdvance(face, 0, flags, &one) == 0 && one == expected && getAdvances(face, 0, 1, flags, &many) == 0 && many == expected,
                "a font without vertical metrics advances by its em height as in FreeType 2.4.11");
    }
    std::int64_t untouched = 77;
    Require(getAdvance(face, 0xffff, FT_LOAD_NO_SCALE | FT_LOAD_VERTICAL_LAYOUT, &untouched) == FT_Err_Invalid_Glyph_Index && untouched == 77 &&
                getAdvance(nullptr, 0, FT_LOAD_NO_SCALE | FT_LOAD_VERTICAL_LAYOUT, &untouched) == FT_Err_Invalid_Face_Handle && untouched == 77,
            "a rejected vertical advance query writes nothing");
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release vertical advance face");
}

void Synthesis() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(forwarded.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize synthesis libraries");
    FreeType::GuestOpenArgs args{};
    args.flags = FT_OPEN_MEMORY;
    args.memory_base = bytes.data();
    args.memory_size = static_cast<std::int64_t>(bytes.size());
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.open(library, nullptr, 0, &face) == FT_Err_Invalid_Argument && face == nullptr, "open face without arguments");
    Require(forwarded.open(nullptr, &args, 0, &face) == FT_Err_Invalid_Library_Handle && face == nullptr, "open face without library");
    {
        Require(forwarded.open(library, &args, 0, &face) == 0 && face && face->glyph, "open memory face through FT_Open_Face");
        FT_Face oracle = nullptr;
        Require(FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0, "open synthesis oracle face");
        Require(face->num_glyphs == oracle->num_glyphs, "glyph count");
        Require(forwarded.pixelSizes(face, 18, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 18, 18) == 0, "synthesis pixel sizes");
        Require(forwarded.load(face, 1, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(oracle, 1, FT_LOAD_DEFAULT) == 0, "load synthesis glyph");
        Require(oracle->glyph->outline.n_points > 0, "synthesis glyph has an outline");
        std::vector<FT_Vector> before(oracle->glyph->outline.points, oracle->glyph->outline.points + oracle->glyph->outline.n_points);
        forwarded.oblique(face->glyph);
        FT_GlyphSlot_Oblique(oracle->glyph);
        const FreeType::GuestGlyphSlotRec& actual = *face->glyph;
        const FT_GlyphSlot expected = oracle->glyph;
        Require(actual.advance.x == expected->advance.x && actual.advance.y == expected->advance.y, "synthesized advance");
        Require(actual.metrics.width == expected->metrics.width && actual.metrics.height == expected->metrics.height, "synthesized metrics");
        Require(actual.outline.n_points == expected->outline.n_points && actual.outline.n_contours == expected->outline.n_contours, "synthesized outline size");
        for (int index = 0; index < expected->outline.n_points; ++index) {
            Require(actual.outline.points[index].x == expected->outline.points[index].x && actual.outline.points[index].y == expected->outline.points[index].y, "synthesized outline points");
        }
        bool changed = expected->outline.n_points != static_cast<int>(before.size());
        for (std::size_t index = 0; !changed && index < before.size(); ++index) {
            changed = before[index].x != expected->outline.points[index].x || before[index].y != expected->outline.points[index].y;
        }
        Require(changed, "synthesis changed the outline");
        Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release synthesis faces");
        face = nullptr;
    }
    forwarded.oblique(nullptr);
    forwarded.embolden(nullptr);
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release synthesis libraries");
}

bool SameSlot(const FreeType::GuestGlyphSlotRec& left, const FreeType::GuestGlyphSlotRec& right) {
    const auto fields = [](const FreeType::GuestGlyphSlotRec& slot) {
        return std::tuple_cat(
            std::tie(slot.library, slot.face, slot.next, slot.glyph_index, slot.generic.data, slot.generic.finalizer, slot.linearHoriAdvance,
                     slot.linearVertAdvance, slot.advance.x, slot.advance.y, slot.format, slot.bitmap_left, slot.bitmap_top, slot.num_subglyphs,
                     slot.subglyphs, slot.control_data, slot.control_len, slot.lsb_delta, slot.rsb_delta, slot.other, slot.internal),
            std::tie(slot.metrics.width, slot.metrics.height, slot.metrics.horiBearingX, slot.metrics.horiBearingY, slot.metrics.horiAdvance,
                     slot.metrics.vertBearingX, slot.metrics.vertBearingY, slot.metrics.vertAdvance),
            std::tie(slot.bitmap.rows, slot.bitmap.width, slot.bitmap.pitch, slot.bitmap.buffer, slot.bitmap.num_grays, slot.bitmap.pixel_mode,
                     slot.bitmap.palette_mode, slot.bitmap.palette),
            std::tie(slot.outline.n_contours, slot.outline.n_points, slot.outline.points, slot.outline.tags, slot.outline.contours,
                     slot.outline.flags));
    };
    return fields(left) == fields(right);
}

void Emboldening() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.init(&library) == 0 && forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 &&
                face && face->glyph,
            "open emboldening face");
    FreeType::GuestGlyphSlotRec* const slot = face->glyph;
    const auto same = [slot](const std::array<std::int64_t, 9>& metrics, const std::vector<GuestVector>& points) {
        const auto& actual = slot->metrics;
        bool equal = std::array<std::int64_t, 9>{actual.width, actual.height, actual.horiBearingX, actual.horiBearingY, actual.horiAdvance,
                                                 actual.vertBearingX, actual.vertBearingY, actual.vertAdvance, slot->advance.x} == metrics &&
                     slot->advance.y == 0 && slot->outline.n_points == points.size();
        for (std::size_t index = 0; equal && index < points.size(); ++index) {
            equal = slot->outline.points[index].x == points[index].x && slot->outline.points[index].y == points[index].y;
        }
        return equal;
    };

    Require(forwarded.pixelSizes(face, 18, 18) == 0 && forwarded.load(face, 1, FT_LOAD_DEFAULT) == 0, "load the 18 pixel glyph");
    forwarded.embolden(slot);
    const std::array<std::int64_t, 9> bold18{688, 880, 64, 832, 880, -384, 192, 1200, 880};
    Require(same(bold18, {{115, 0}, {115, 854}, {739, 854}, {739, 0}}), "emboldening by FT_MulFix(units_per_EM, y_scale) / 24 keeps horiBearingY");
    Require(forwarded.renderGlyph(slot, FT_RENDER_MODE_NORMAL) == 0 && slot->format == FT_GLYPH_FORMAT_BITMAP, "render the emboldened glyph");
    const auto& rendered = slot->metrics;
    Require(rendered.width == 688 && rendered.height == 880 && rendered.horiBearingY == 832 && rendered.vertAdvance == 1200 && slot->advance.x == 880,
            "rendering keeps the emboldened metrics");

    Require(forwarded.pixelSizes(face, 16, 16) == 0 && forwarded.load(face, 1, FT_LOAD_DEFAULT) == 0 && slot->outline.n_points == 4, "load the 16 pixel glyph");
    const GuestVector quadrilateral[] = {{0, 0}, {640, 0}, {640, 60}, {600, 20}};
    for (std::size_t index = 0; index < 4; ++index) slot->outline.points[index] = quadrilateral[index];
    slot->metrics.horiAdvance += 64;
    slot->advance.x += 64;
    forwarded.embolden(slot);
    Require(same({618, 810, 64, 768, 810, -320, 192, 1066, 810}, {{21, 21}, {682, 0}, {682, 130}, {612, 62}}),
            "emboldening moves points along the 2.4.11 bisector");

    Require(forwarded.pixelSizes(face, 24, 24) == 0 && forwarded.load(face, 1, FT_LOAD_RENDER) == 0 && slot->format == FT_GLYPH_FORMAT_BITMAP,
            "load the 24 pixel bitmap");
    const FreeType::GuestGlyphSlotRec before = *slot;
    forwarded.embolden(slot);
    Require(slot->bitmap.width == before.bitmap.width + 1 && slot->bitmap.rows == before.bitmap.rows + 1 && slot->bitmap_top == before.bitmap_top + 1 &&
                slot->metrics.width == before.metrics.width + 64 && slot->metrics.height == before.metrics.height + 64 &&
                slot->metrics.horiBearingY == before.metrics.horiBearingY && slot->metrics.horiAdvance == before.metrics.horiAdvance + 64 &&
                slot->metrics.vertAdvance == before.metrics.vertAdvance + 64 && slot->advance.x == before.advance.x + 64,
            "a bitmap grows by the 2.4.11 strength rounded down to whole pixels");

    if constexpr (sizeof(FT_Long) == sizeof(std::int64_t)) {
        Require(forwarded.pixelSizes(face, 18, 18) == 0 && forwarded.load(face, 1, FT_LOAD_DEFAULT) == 0 && slot->format == FT_GLYPH_FORMAT_OUTLINE,
                "reload the 18 pixel glyph");
        const FreeType::GuestSizeRequestRec huge{FT_SIZE_REQUEST_TYPE_NOMINAL, 0, 3 * (std::int64_t{1} << 46), 0, 0};
        Require(forwarded.requestSize(face, &huge) == FT_Err_Invalid_Pixel_Size && face->size->metrics.y_scale == 13835058055282164,
                "a failed size request leaves its scale");
        const FreeType::GuestGlyphSlotRec loaded = *slot;
        const std::vector<GuestVector> loadedPoints(slot->outline.points, slot->outline.points + slot->outline.n_points);
        bool overflowed = false;
        try {
            forwarded.embolden(slot);
        } catch (const std::exception& error) {
            overflowed = std::strstr(error.what(), "signed 64-bit overflow") != nullptr;
        }
        bool samePoints = slot->outline.n_points == loadedPoints.size();
        for (std::size_t index = 0; samePoints && index < loadedPoints.size(); ++index) {
            samePoints = slot->outline.points[index].x == loadedPoints[index].x && slot->outline.points[index].y == loadedPoints[index].y;
        }
        Require(overflowed && std::memcmp(&loaded.metrics, &slot->metrics, sizeof(loaded.metrics)) == 0 && slot->advance.x == loaded.advance.x && samePoints,
                "a strength whose FT_MulFix product overflows throws and leaves the slot");

        Require(forwarded.pixelSizes(face, 24, 24) == 0 && forwarded.load(face, 1, FT_LOAD_RENDER) == 0 && slot->format == FT_GLYPH_FORMAT_BITMAP &&
                    slot->bitmap.buffer && slot->bitmap.rows > 0,
                "reload the 24 pixel bitmap");
        const FreeType::GuestSizeRequestRec tall{FT_SIZE_REQUEST_TYPE_NOMINAL, 0, std::int64_t{1} << 44, 0, 0};
        Require(forwarded.requestSize(face, &tall) == FT_Err_Invalid_Pixel_Size && face->size->metrics.y_scale == 1152921504606847,
                "a failed size request leaves a scale whose vertical strength passes FT_INT_MAX pixels");
        const FreeType::GuestGlyphSlotRec rendered = *slot;
        const std::vector<unsigned char> pixels(slot->bitmap.buffer, slot->bitmap.buffer + std::size_t{slot->bitmap.rows} * static_cast<std::size_t>(slot->bitmap.pitch));
        forwarded.embolden(slot);
        Require(SameSlot(rendered, *slot) && std::equal(pixels.begin(), pixels.end(), slot->bitmap.buffer),
                "a bitmap strength past FT_INT_MAX pixels leaves the slot and its buffer");
    }
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release emboldening face and library");
}

void Variations() {
    const auto fvar = FontFixture::Words({1, 0, 16, 2, 1, 20, 0, 8, 0x7767, 0x6874, 0x0064, 0, 0x0190, 0, 0x0384, 0, 0, 256});
    const auto gvar = FontFixture::Words({1, 0, 1, 0, 0, 0, 3, 0, 0, 28, 0, 0, 0, 0});
    const auto bytes = FontFixture::BuildFont(3, {{"fvar", fvar}, {"gvar", gvar}});
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.init(&library) == 0, "initialize variation library");
    Require(forwarded.newMemoryFace(library, bytes.data(), bytes.size(), 0, &face) == 0, "open variable face");
    std::int64_t design = 650 * 65536;
    std::int64_t blend = 32768;
    Require(variations.varDesign(face, 1, &design) == 0 && (face->face_flags & FT_FACE_FLAG_VARIATION), "apply design coordinates");
    Require(variations.varBlend(face, 1, &blend) == 0, "apply blend coordinates");
    Require(variations.varDesign(face, 0, nullptr) == 0 && !(face->face_flags & FT_FACE_FLAG_VARIATION), "reset design coordinates");
    FT_Library native = nullptr;
    FT_Face oracle = nullptr;
    Require(FT_Init_FreeType(&native) == 0, "initialize native variation library");
    Require(FT_New_Memory_Face(native, bytes.data(), bytes.size(), 0, &oracle) == 0, "open native variable face");
    FT_Long nativeDesign = design;
    Require(variations.mmDesign(face, 1, &design) == FT_Set_MM_Design_Coordinates(oracle, 1, &nativeDesign), "MM design result");
    FT_Fixed nativeBlend = blend;
    Require(variations.mmBlend(face, 1, &blend) == 0 && FT_Set_Var_Blend_Coordinates(oracle, 1, &nativeBlend) == 0, "MM blend result");
    Require((face->face_flags & FT_FACE_FLAG_VARIATION) && (oracle->face_flags & FT_FACE_FLAG_VARIATION), "MM blend variation flag");
    Require(FT_Done_Face(oracle) == 0 && FT_Done_FreeType(native) == 0, "release native variation face and library");
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release variation face and library");
}

using Events = std::vector<std::array<std::int64_t, 7>>;

int Add(void* user, int kind, GuestVector first, GuestVector second = {}, GuestVector third = {}) {
    static_cast<Events*>(user)->push_back({kind, first.x, first.y, second.x, second.y, third.x, third.y});
    return 0;
}

GuestVector Guest(const FT_Vector* point) { return {point->x, point->y}; }

int NativeMove(const FT_Vector* to, void* user) { return Add(user, 1, Guest(to)); }
int NativeLine(const FT_Vector* to, void* user) { return Add(user, 2, Guest(to)); }
int NativeConic(const FT_Vector* control, const FT_Vector* to, void* user) { return Add(user, 3, Guest(control), Guest(to)); }
int NativeCubic(const FT_Vector* first, const FT_Vector* second, const FT_Vector* to, void* user) {
    return Add(user, 4, Guest(first), Guest(second), Guest(to));
}
int APS5_VABI GuestMove(const GuestVector* to, void* user) { return Add(user, 1, *to); }
int APS5_VABI GuestLine(const GuestVector* to, void* user) { return Add(user, 2, *to); }
int APS5_VABI GuestConic(const GuestVector* control, const GuestVector* to, void* user) { return Add(user, 3, *control, *to); }
int APS5_VABI GuestCubic(const GuestVector* first, const GuestVector* second, const GuestVector* to, void* user) {
    return Add(user, 4, *first, *second, *to);
}

struct TrackKerningExports {
    decltype(&FT_Get_Track_Kerning_nid_postfix) query;
    decltype(&FT_Init_FreeType_nid_postfix) init;
    decltype(&FT_Done_FreeType_nid_postfix) finish;
    decltype(&FT_New_Memory_Face_nid_postfix) newMemoryFace;
    decltype(&FT_Done_Face_nid_postfix) doneFace;
};

void TrackKerning(const TrackKerningExports& api) {
    const auto font = Type1Fixture::Font();
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(api.init(&library) == 0, "initialize guest track kerning library");
    Require(api.newMemoryFace(library, font.data(), font.size(), 0, &face) == 0, "open guest Type 1 face");

    FT_Library nativeLibrary = nullptr;
    FT_Face nativeFace = nullptr;
    Require(FT_Init_FreeType(&nativeLibrary) == 0, "initialize native track kerning library");
    Require(FT_New_Memory_Face(nativeLibrary, font.data(), static_cast<FT_Long>(font.size()), 0, &nativeFace) == 0,
            "open native Type 1 face");

    std::string afm = Type1Fixture::Afm();
    afm.insert(afm.find("StartKernPairs"), "StartTrackKern 1\nTrackKern -1 8 -2 16 2\nEndTrackKern\n");
    FT_Open_Args args{};
    args.flags = FT_OPEN_MEMORY;
    args.memory_base = reinterpret_cast<const FT_Byte*>(afm.data());
    args.memory_size = static_cast<FT_Long>(afm.size());
    Require(FT_Attach_Stream(static_cast<FreeType::GuestFace*>(face->internal)->host, &args) == 0, "attach guest AFM track");
    Require(FT_Attach_Stream(nativeFace, &args) == 0, "attach native AFM track");

    constexpr std::int64_t sentinel = 0x123456789a;
    for (const FT_Fixed pointSize : {6L << 16, 10L << 16, 12L << 16, 18L << 16}) {
        FT_Fixed expected = 37;
        std::int64_t actual = sentinel;
        Require(FT_Get_Track_Kerning(nativeFace, pointSize, -1, &expected) == 0 && expected != 37, "compute native track kerning");
        Require(api.query(face, pointSize, -1, &actual) == 0 && actual == expected, "match native track kerning");
    }
    FT_Fixed nativeMissing = 37;
    std::int64_t guestMissing = sentinel;
    Require(FT_Get_Track_Kerning(nativeFace, 12 << 16, 1, &nativeMissing) == 0 && nativeMissing == 37, "native missing track preserves output");
    Require(api.query(face, 12 << 16, 1, &guestMissing) == 0 && guestMissing == sentinel, "guest missing track preserves output");
    Require(api.query(nullptr, 12 << 16, -1, &guestMissing) == FT_Err_Invalid_Face_Handle && guestMissing == sentinel,
            "invalid face preserves output");

    Require(api.doneFace(face) == 0 && api.finish(library) == 0, "release guest track kerning library");
    Require(FT_Done_Face(nativeFace) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release native track kerning library");
}

void Trigonometry() {
    struct Case {
        std::int64_t angle;
        std::int64_t sine;
        std::int64_t tangent;
        GuestVector unit;
    };
    constexpr std::int64_t degree = 1 << 16;
    const std::array<Case, 5> cases{{
        {0, 0, 0, {65536, -1}},
        {30 * degree, 32768, 37837, {56755, 32768}},
        {45 * degree, 46340, 65536, {46340, 46340}},
        {120 * degree, 56755, -113512, {-32769, 56755}},
        {-30 * degree, -32768, -37837, {56755, -32769}},
    }};
    for (const Case& test : cases) {
        Require(ot.sin(test.angle) == test.sine, "FT_Sin follows FreeType 2.4.11");
        Require(ot.tan(test.angle) == test.tangent, "FT_Tan follows FreeType 2.4.11");
        GuestVector actual{};
        ot.vectorUnit(&actual, test.angle);
        Require(actual.x == test.unit.x && actual.y == test.unit.y, "FT_Vector_Unit follows FreeType 2.4.11");
    }
}

void MultiMaster(decltype(&FT_Get_Multi_Master_nid_postfix) query) {
    struct Axis {
        const char* name;
        std::int64_t minimum;
        std::int64_t maximum;
    };
    struct Master {
        std::uint32_t numAxis;
        std::uint32_t numDesigns;
        std::array<Axis, T1_MAX_MM_AXIS> axes;
    };
    static_assert(sizeof(Axis) == 24 && sizeof(Master) == 104);

    FreeType::GuestLibrary* guestLibrary = nullptr;
    FT_Library nativeLibrary = nullptr;
    Require(forwarded.init(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init multi-master libraries");
    for (const auto& bytes : {Type1Fixture::MultipleMasterFont(), Type1Fixture::Font({})}) {
        FreeType::GuestFaceRec* guest = nullptr;
        FT_Face native = nullptr;
        Require(forwarded.newMemoryFace(guestLibrary, bytes.data(), bytes.size(), 0, &guest) == 0, "open guest Type 1 face");
        Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), bytes.size(), 0, &native) == 0, "open native Type 1 face");

        Master actual{0x1234, 0x5678, {}};
        actual.axes.fill({nullptr, -12345, 12345});
        const Master before = actual;
        FT_Multi_Master expected{};
        const int error = FT_Get_Multi_Master(native, &expected);
        Require(query(guest, &actual) == error, "multi-master result");
        if (error == 0) {
            Require(actual.numAxis == expected.num_axis && actual.numDesigns == expected.num_designs && actual.numAxis == 1,
                    "multi-master counts");
            const auto& axis = actual.axes[0];
            Require(axis.name && std::strcmp(axis.name, expected.axis[0].name) == 0, "multi-master axis name");
            Require(axis.minimum == expected.axis[0].minimum && axis.maximum == expected.axis[0].maximum, "multi-master axis bounds");
            for (std::size_t index = actual.numAxis; index < actual.axes.size(); ++index) {
                Require(std::memcmp(&actual.axes[index], &before.axes[index], sizeof(Axis)) == 0, "preserve inactive axes");
            }
        } else {
            Require(std::memcmp(&actual, &before, sizeof(Master)) == 0, "preserve multi-master output on failure");
        }
        Require(query(guest, nullptr) == FT_Get_Multi_Master(native, nullptr), "multi-master null output");
        Require(forwarded.doneFace(guest) == 0 && FT_Done_Face(native) == 0, "release Type 1 faces");
    }
    Master output{};
    Require(query(nullptr, &output) == FT_Err_Invalid_Face_Handle, "multi-master null face");
    Require(query(nullptr, nullptr) == FT_Get_Multi_Master(nullptr, nullptr), "multi-master null face and output");
    Require(forwarded.finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release multi-master libraries");
}

void VariantSelectors(decltype(&FT_Face_GetCharsOfVariant_nid_postfix) getChars,
                      decltype(&FT_Face_GetVariantSelectors_nid_postfix) getSelectors,
                      decltype(&FT_Face_GetVariantsOfChar_nid_postfix) getVariants) {
    Require(getChars(nullptr, 0xFE0F) == nullptr, "null face chars of variant");
    Require(getSelectors(nullptr) == nullptr, "null face variant selectors");
    Require(getVariants(nullptr, 'A') == nullptr, "null face variants of char");
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.init(&library) == 0, "init variant selectors library");
    const auto font = SquareGlyphFont('A', 800);
    Require(forwarded.newMemoryFace(library, font.data(), font.size(), 0, &face) == 0, "open font for variant selectors");
    Require(getChars(face, 0xFE0F) == nullptr, "font chars of variant");
    Require(getSelectors(face) == nullptr, "font variant selectors");
    Require(getVariants(face, 'A') == nullptr, "font variants of char");
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release variant selectors face and library");
}

void CharVariantIndex(decltype(&FT_Face_GetCharVariantIndex_nid_postfix) query) {
    auto cmap = FontFixture::Words({0, 2, 3, 1, 0, 20, 0, 5, 0, 52,
        4, 32, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 1 - 'A', 1, 0, 0});
    constexpr std::array<unsigned char, 49> format14{
        0, 14, 0, 0, 0, 49, 0, 0, 0, 2,
        0, 0xFE, 0x0F, 0, 0, 0, 32, 0, 0, 0, 0,
        0x0E, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 40,
        0, 0, 0, 1, 0, 0, 'A', 0,
        0, 0, 0, 1, 0, 0, 'A', 0, 2
    };
    cmap.insert(cmap.end(), format14.begin(), format14.end());
    const auto bytes = FontFixture::BuildFont(3, {{"cmap", cmap}});
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FreeType::GuestFaceRec* guest = nullptr;
    FT_Library nativeLibrary = nullptr;
    FT_Face native = nullptr;
    Require(forwarded.init(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init selector libraries");
    Require(forwarded.newMemoryFace(guestLibrary, bytes.data(), bytes.size(), 0, &guest) == 0, "open guest format 14 face");
    Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), bytes.size(), 0, &native) == 0, "open native format 14 face");
    Require(FT_Get_Char_Index(native, 'A') == 1, "base Unicode glyph");
    Require(query(nullptr, 'A', 0xFE0F) == 0, "missing selector face");
    const auto* selected = guest->charmap;
    struct Case {
        std::uint64_t character;
        std::uint64_t selector;
        std::uint32_t glyph;
    };
    constexpr Case cases[]{{'A', 0xFE0F, 1}, {'A', 0xE0100, 2}, {'B', 0xFE0F, 0}, {'A', 0xE0101, 0},
                           {0x100000041ull, 0x1000E0100ull, 2}};
    for (const auto& test : cases) {
        const auto expected = FT_Face_GetCharVariantIndex(native, static_cast<std::uint32_t>(test.character),
                                                         static_cast<std::uint32_t>(test.selector));
        Require(expected == test.glyph && query(guest, test.character, test.selector) == expected, "format 14 glyph index");
    }
    Require(guest->charmap == selected, "preserve selected Unicode charmap");
    Require(forwarded.doneFace(guest) == 0 && FT_Done_Face(native) == 0, "release selector faces");
    Require(forwarded.finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release selector libraries");
}

void FontFormat(decltype(&FT_Get_Font_Format_nid_postfix) getFormat) {
    Require(getFormat(nullptr) == nullptr, "null face font format");
    FreeType::GuestLibrary* library = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    Require(forwarded.init(&library) == 0, "init font format library");
    const auto font = SquareGlyphFont('A', 800);
    Require(forwarded.newMemoryFace(library, font.data(), font.size(), 0, &face) == 0, "open font format face");
    const char* format = getFormat(face);
    Require(format && std::strcmp(format, "TrueType") == 0, "font format TrueType");
    Require(forwarded.doneFace(face) == 0 && forwarded.finish(library) == 0, "release font format face and library");
}

void PfrQueries(decltype(&FT_Get_PFR_Advance_nid_postfix) getAdvance,
                decltype(&FT_Get_PFR_Kerning_nid_postfix) getKerning,
                decltype(&FT_Get_PFR_Metrics_nid_postfix) getMetrics) {
    std::int64_t advance = 7;
    GuestVector kerning{11, 13};
    std::uint32_t outlineRes = 1;
    std::uint32_t metricsRes = 2;
    std::int64_t xScale = 3;
    std::int64_t yScale = 4;
    FT_Pos nativeAdvance = 7;
    FT_Vector nativeKerning{11, 13};
    FT_UInt nativeOutline = 1;
    FT_UInt nativeMetrics = 2;
    FT_Fixed nativeX = 3;
    FT_Fixed nativeY = 4;
    Require(getAdvance(nullptr, 0, &advance) == FT_Err_Invalid_Argument, "pfr advance null face");
    Require(getKerning(nullptr, 0, 0, &kerning) == FT_Err_Invalid_Argument, "pfr kerning null face");
    Require(getMetrics(nullptr, &outlineRes, &metricsRes, &xScale, &yScale) == FT_Err_Invalid_Argument, "pfr metrics null face");
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FT_Library nativeLibrary = nullptr;
    Require(forwarded.init(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init pfr libraries");
    const auto font = SquareGlyphFont('A', 800);
    FreeType::GuestFaceRec* guestFace = nullptr;
    FT_Face nativeFace = nullptr;
    Require(forwarded.newMemoryFace(guestLibrary, font.data(), font.size(), 0, &guestFace) == 0 &&
            FT_New_Memory_Face(nativeLibrary, font.data(), font.size(), 0, &nativeFace) == 0, "open pfr test faces");
    Require(getAdvance(guestFace, 0, &advance) == FT_Get_PFR_Advance(nativeFace, 0, &nativeAdvance), "pfr advance non-pfr face");
    Require(getKerning(guestFace, 0, 0, &kerning) == FT_Get_PFR_Kerning(nativeFace, 0, 0, &nativeKerning), "pfr kerning non-pfr face");
    Require(getMetrics(guestFace, &outlineRes, &metricsRes, &xScale, &yScale) ==
            FT_Get_PFR_Metrics(nativeFace, &nativeOutline, &nativeMetrics, &nativeX, &nativeY), "pfr metrics non-pfr face");
    Require(forwarded.doneFace(guestFace) == 0 && FT_Done_Face(nativeFace) == 0, "release pfr faces");
    Require(forwarded.finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release pfr libraries");
}

void Outlines() {
    std::vector<GuestVector> points{{0, 0}, {640, 0}, {640, 640}, {0, 640}, {64, 64}, {320, 576}, {576, 64}, {320, 32}, {200, 100}};
    std::vector<unsigned char> tags{FT_CURVE_TAG_ON, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC, FT_CURVE_TAG_ON,
                                    FT_CURVE_TAG_ON, FT_CURVE_TAG_CUBIC, FT_CURVE_TAG_CUBIC, FT_CURVE_TAG_ON, FT_CURVE_TAG_CONIC};
    std::vector<std::uint16_t> contours{3, 8};
    std::vector<FT_Vector> nativePoints;
    for (const auto& point : points) nativePoints.push_back({static_cast<FT_Pos>(point.x), static_cast<FT_Pos>(point.y)});
    GuestOutline outline{2, 9, points.data(), tags.data(), contours.data(), FT_OUTLINE_EVEN_ODD_FILL};
    FT_Outline native{2, 9, nativePoints.data(), tags.data(), contours.data(), FT_OUTLINE_EVEN_ODD_FILL};

    Require(ot.orientation(&outline) == FT_Outline_Get_Orientation(&native), "orientation");
    Require(ot.orientation(&outline) == FT_ORIENTATION_POSTSCRIPT, "counter-clockwise outline");
    Require(ot.orientation(nullptr) == FT_ORIENTATION_TRUETYPE, "null outline orientation");

    constexpr std::int64_t largeOffset = 0x1000100;
    std::vector<GuestVector> translated{{largeOffset, largeOffset}, {largeOffset + 640, largeOffset},
                                        {largeOffset + 640, largeOffset + 640}, {largeOffset, largeOffset + 640}};
    std::vector<unsigned char> translatedTags(4, FT_CURVE_TAG_ON);
    std::vector<std::uint16_t> translatedContours{3};
    GuestOutline translatedOutline{1, 4, translated.data(), translatedTags.data(), translatedContours.data(), 0};
    Require(ot.orientation(&translatedOutline) == FT_ORIENTATION_POSTSCRIPT, "translated counter-clockwise outline");

    std::vector<GuestVector> reversed(translated.rbegin(), translated.rend());
    GuestOutline reversedOutline{1, 4, reversed.data(), translatedTags.data(), translatedContours.data(), 0};
    Require(ot.orientation(&reversedOutline) == FT_ORIENTATION_TRUETYPE, "reversed translated clockwise outline");

    std::vector<GuestVector> degenerate{{largeOffset, largeOffset}, {largeOffset + 320, largeOffset}, {largeOffset + 640, largeOffset}};
    std::vector<std::uint16_t> degenerateContours{2};
    GuestOutline degenerateOutline{1, 3, degenerate.data(), translatedTags.data(), degenerateContours.data(), 0};
    Require(ot.orientation(&degenerateOutline) == FT_ORIENTATION_NONE, "degenerate translated outline");

    GuestOutline emptyOutline{};
    Require(ot.orientation(&emptyOutline) == FT_ORIENTATION_TRUETYPE, "empty outline orientation");
    GuestOutline zeroContours{0, 4, translated.data(), nullptr, nullptr, 0};
    Require(ot.orientation(&zeroContours) == FT_ORIENTATION_NONE, "zero contour outline orientation");
    GuestOutline negativePoints{1, 0x8000, nullptr, nullptr, nullptr, 0};
    Require(ot.orientation(&negativePoints) == FT_ORIENTATION_TRUETYPE, "signed negative point count orientation");

    for (const auto [shift, delta] : {std::pair{0, std::int64_t{0}}, std::pair{2, std::int64_t{-7}}}) {
        Events actual;
        Events expected;
        const GuestOutlineFuncs functions{GuestMove, GuestLine, GuestConic, GuestCubic, shift, delta};
        const FT_Outline_Funcs nativeFunctions{NativeMove, NativeLine, NativeConic, NativeCubic, shift, static_cast<FT_Pos>(delta)};
        Require(ot.decompose(&outline, &functions, &actual) == FT_Outline_Decompose(&native, &nativeFunctions, &expected), "decompose result");
        Require(!actual.empty() && actual == expected, "decompose events");
    }
    Require(ot.decompose(nullptr, nullptr, nullptr) == FT_Err_Invalid_Outline, "decompose null outline");

    std::vector<GuestVector> copiedPoints(points.size());
    std::vector<unsigned char> copiedTags(tags.size());
    std::vector<std::uint16_t> copiedContours(contours.size());
    auto copyPtr = std::make_unique<GuestOutline>(GuestOutline{2, 9, copiedPoints.data(), copiedTags.data(), copiedContours.data(), FT_OUTLINE_OWNER});
    auto& copy = *copyPtr;
    Require(ot.copy(&outline, &copy) == FT_Err_Ok, "copy");
    for (std::size_t index = 0; index < points.size(); ++index) {
        Require(copiedPoints[index].x == points[index].x && copiedPoints[index].y == points[index].y && copiedTags[index] == tags[index], "copied points");
    }
    Require(copiedContours == contours && copy.flags == (FT_OUTLINE_EVEN_ODD_FILL | FT_OUTLINE_OWNER), "copied contours and flags");
    copy.n_points = 8;
    Require(ot.copy(&outline, &copy) == FT_Err_Invalid_Argument, "copy size mismatch");
    Require(ot.copy(nullptr, &copy) == FT_Err_Invalid_Outline, "copy null source");
}

struct LoadedBitmapExports {
    decltype(&FT_Set_Pixel_Sizes_nid_postfix) pixelSizes;
    decltype(&FT_Load_Glyph_nid_postfix) loadGlyph;
    decltype(&FT_Load_Char_nid_postfix) loadChar;
    decltype(&FT_Render_Glyph_nid_postfix) render;
    decltype(&FT_Set_Transform_nid_postfix) transform;
} loadedBitmaps;

bool ClearedBitmap(const FreeType::GuestGlyphSlotRec& slot, std::uint16_t grays) {
    const FreeType::GuestBitmap& bitmap = slot.bitmap;
    return bitmap.rows == 0 && bitmap.width == 0 && bitmap.pitch == 0 && bitmap.buffer == nullptr && bitmap.pixel_mode == 0 &&
           bitmap.num_grays == grays && slot.bitmap_left == 0 && slot.bitmap_top == 0;
}

bool SameBitmap(const FreeType::GuestGlyphSlotRec& slot, FT_GlyphSlot expected) {
    const FreeType::GuestBitmap& bitmap = slot.bitmap;
    const FT_Bitmap& oracle = expected->bitmap;
    return bitmap.rows == oracle.rows && bitmap.width == oracle.width && bitmap.pitch == oracle.pitch && bitmap.num_grays == oracle.num_grays &&
           bitmap.pixel_mode == oracle.pixel_mode && slot.bitmap_left == expected->bitmap_left && slot.bitmap_top == expected->bitmap_top &&
           oracle.rows != 0 && bitmap.buffer && std::memcmp(bitmap.buffer, oracle.buffer, std::size_t{oracle.rows} * static_cast<std::size_t>(oracle.pitch)) == 0;
}

bool SameLoadedGlyph(const FreeType::GuestGlyphSlotRec& slot, FT_GlyphSlot expected) {
    const auto& metrics = slot.metrics;
    const FT_Glyph_Metrics& oracle = expected->metrics;
    return metrics.width == oracle.width && metrics.height == oracle.height && metrics.horiBearingX == oracle.horiBearingX &&
           metrics.horiBearingY == oracle.horiBearingY && metrics.horiAdvance == oracle.horiAdvance && slot.advance.x == expected->advance.x &&
           slot.format == static_cast<std::uint32_t>(expected->format) && slot.outline.n_points == expected->outline.n_points;
}

void LoadedBitmaps() {
    const std::vector<unsigned char> bytes = SquareGlyphFont('A', 700);
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize loaded bitmap libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
            "open loaded bitmap faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size loaded bitmap faces");
    const FreeType::GuestGlyphSlotRec& slot = *face->glyph;

    Require(loadedBitmaps.loadGlyph(face, 1, FT_LOAD_DEFAULT) == 0 && FT_Load_Glyph(oracle, 1, FT_LOAD_DEFAULT) == 0, "load an unrendered glyph");
    Require(oracle->glyph->bitmap.width != 0 && oracle->glyph->bitmap.rows != 0, "bundled FreeType presets the bitmap of an unrendered glyph");
    Require(SameLoadedGlyph(slot, oracle->glyph) && ClearedBitmap(slot, 0), "a fresh slot keeps a cleared bitmap and zero num_grays");

    Require(loadedBitmaps.loadGlyph(face, 1, FT_LOAD_RENDER) == 0 && FT_Load_Glyph(oracle, 1, FT_LOAD_RENDER) == 0, "load a rendered glyph");
    Require(SameLoadedGlyph(slot, oracle->glyph) && SameBitmap(slot, oracle->glyph), "FT_LOAD_RENDER renders the bitmap");

    Require(loadedBitmaps.loadChar(face, 'A', FT_LOAD_TARGET_MONO) == 0 && FT_Load_Char(oracle, 'A', FT_LOAD_TARGET_MONO) == 0, "load an unrendered character");
    Require(oracle->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_MONO, "bundled FreeType presets a monochrome bitmap");
    Require(SameLoadedGlyph(slot, oracle->glyph) && ClearedBitmap(slot, 256), "an unrendered load frees the bitmap and keeps num_grays");

    Require(loadedBitmaps.render(face->glyph, FT_RENDER_MODE_MONO) == 0 && FT_Render_Glyph(oracle->glyph, FT_RENDER_MODE_MONO) == 0, "render the loaded character");
    Require(SameBitmap(slot, oracle->glyph), "FT_Render_Glyph renders a slot with a cleared bitmap");

    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release loaded bitmap faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release loaded bitmap libraries");
}

std::vector<unsigned char> RoundedComponentFont(bool vertical, std::map<std::string, std::vector<unsigned char>> extra = {}, bool instructed = false) {
    std::map<std::string, std::vector<unsigned char>> tables = std::move(extra);
    std::vector<unsigned char> glyf = FontFixture::Words({1, 100, 0, 400, 700, 3, 0, 0x0101, 0x0101, 100, 0, 300, 0, 0, 700, 0, -700,
                                                          -1, 117, -20, 530, 970, 0x27, 1, 17, -20, instructed ? 0x107 : 0x07, 1, 130, 270});
    if (instructed) {
        const std::vector<unsigned char> instructions = FontFixture::Words({1, 0});
        glyf.insert(glyf.end(), instructions.begin(), instructions.end());
    }
    tables["glyf"] = std::move(glyf);
    tables["loca"] = FontFixture::Words({0, 0, 17, instructed ? 32 : 30});
    tables["maxp"] = FontFixture::Words({1, 0, 3, 4, 1, 8, 2, 2, 0, 0, 0, 0, 0, 0, 2, 1});
    if (vertical) {
        tables["vhea"] = FontFixture::Words({1, 0, 880, -120, 0, 1000, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1});
        tables["vmtx"] = FontFixture::Words({1000, 50, 60, 70});
    } else {
        tables["cmap"] = FontFixture::Words({0, 1, 3, 1, 0, 12, 4, 32, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 2 - 'A', 1, 0, 0});
    }
    return FontFixture::BuildFont(3, std::move(tables));
}

std::vector<unsigned char> TrickyName() {
    return FontFixture::Words({0, 1, 18, 3, 1, 0x409, 1, 14, 0, 'M', 'i', 'n', 'g', 'L', 'i', 'U'});
}

std::vector<unsigned char> WideComponentFont() {
    std::vector<unsigned char> glyf = FontFixture::Words({1, 100, 0, 400, 700, 3, 0, 0x0101, 0x0101, 100, 0, 300, 0, 0, 700, 0, -700, -1, 0, 0, 0, 0});
    for (int component = 0; component < 10000; ++component) {
        FontFixture::Put16(glyf, component + 1 < 10000 ? 0x22 : 0x02);
        FontFixture::Put16(glyf, component ? 1 : 2);
        FontFixture::Put16(glyf, 0x0101);
    }
    std::vector<unsigned char> loca = FontFixture::Words({0, 0, 17, static_cast<int>(glyf.size() / 2)});
    return FontFixture::BuildFont(3, {{"glyf", glyf}, {"loca", loca}, {"maxp", FontFixture::Words({1, 0, 3, 4, 1, 0xFFFF, 0xFFFF, 2, 0, 0, 0, 0, 0, 0, 0xFFFF, 1})}});
}

std::vector<unsigned char> DeepComponentFont() {
    std::vector<unsigned char> glyf = FontFixture::Words({1, 100, 0, 400, 700, 3, 0, 0x0101, 0x0101, 100, 0, 300, 0, 0, 700, 0, -700});
    std::vector<unsigned char> loca = FontFixture::Words({0, 0, 17});
    const auto finish = [&] { FontFixture::Put16(loca, static_cast<int>(glyf.size() / 2)); };
    const auto composite = [&](const std::vector<std::array<int, 4>>& components) {
        for (const int word : {-1, 0, 0, 0, 0}) FontFixture::Put16(glyf, word);
        for (std::size_t index = 0; index < components.size(); ++index) {
            const auto& [flags, glyph, x, y] = components[index];
            for (const int word : {index + 1 < components.size() ? flags | 0x20 : flags, glyph, x, y}) FontFixture::Put16(glyf, word);
        }
        finish();
    };
    for (const int word : {1, 0, 0, 0, 0, 4095, 0}) FontFixture::Put16(glyf, word);
    for (int run = 0; run < 16; ++run) FontFixture::Put16(glyf, 0x39FF);
    finish();
    for (int glyph = 3; glyph < 33; ++glyph) composite({{7, glyph - 1, 17, -20}, {7, glyph - 1, 130, 270}});
    composite(std::vector<std::array<int, 4>>(256, {3, 0, 17, -20}));
    std::vector<std::array<int, 4>> wide(257, {3, 33, 17, -20});
    wide.front() = {7, 1, 17, -20};
    composite(wide);
    return FontFixture::BuildFont(35, {{"glyf", glyf}, {"loca", loca}, {"maxp", FontFixture::Words({1, 0, 35, 4096, 1, 0xFFFF, 0xFFFF, 2, 0, 0, 0, 0, 0, 0, 257, 30})}});
}

bool HasPoints(const FreeType::GuestGlyphSlotRec& slot, const std::array<GuestVector, 8>& points) {
    if (slot.format != FT_GLYPH_FORMAT_OUTLINE || slot.outline.n_points != points.size() || !slot.outline.points) return false;
    const GuestVector* point = slot.outline.points;
    for (const GuestVector& expected : points) {
        if (point->x != expected.x || point->y != expected.y) return false;
        ++point;
    }
    return true;
}

bool SamePoints(const FreeType::GuestGlyphSlotRec& slot, const FT_Outline& expected) {
    if (slot.format != FT_GLYPH_FORMAT_OUTLINE || slot.outline.n_points != expected.n_points || !slot.outline.points) return false;
    for (std::size_t index = 0; index < expected.n_points; ++index) {
        if (slot.outline.points[index].x != expected.points[index].x || slot.outline.points[index].y != expected.points[index].y) return false;
    }
    return true;
}

bool HasRoundedMetrics(const FreeType::GuestGlyphSlotRec& slot, std::int64_t vertBearingY) {
    const auto& metrics = slot.metrics;
    return metrics.width == 474 && metrics.height == 1126 && metrics.horiBearingX == -20 && metrics.horiBearingY == 1126 && metrics.horiAdvance == 576 &&
           metrics.vertBearingX == -308 && metrics.vertBearingY == vertBearingY && metrics.vertAdvance == 1152 && slot.advance.x == 576 && slot.advance.y == 0;
}

constexpr std::array<GuestVector, 8> RoundedComponentPoints = {{{-20, 0}, {-20, 806}, {326, 806}, {326, 0}, {108, 320}, {108, 1126}, {454, 1126}, {454, 320}}};

void ComponentOffsets() {
    constexpr std::array<GuestVector, 8> transformed = {{{172, -64}, {374, 742}, {720, 742}, {518, -64}, {380, 256}, {582, 1062}, {928, 1062}, {726, 256}}};
    for (const bool vertical : {false, true}) {
        const std::vector<unsigned char> bytes = RoundedComponentFont(vertical);
        const std::int64_t vertBearingY = vertical ? 73 : 13;
        const std::uint64_t code = vertical ? 2 : 'A';
        FreeType::GuestLibrary* library = nullptr;
        FT_Library native = nullptr;
        FreeType::GuestFaceRec* face = nullptr;
        FT_Face oracle = nullptr;
        Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize component offset libraries");
        Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                    FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
                "open component offset faces");
        Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size component offset faces");
        Require(FT_Load_Glyph(oracle, 2, FT_LOAD_NO_HINTING) == 0 && oracle->glyph->outline.n_points == 8 && oracle->glyph->outline.points[4].x == 130 &&
                    oracle->glyph->outline.points[4].y == 311 && oracle->glyph->metrics.vertBearingY != vertBearingY,
                "bundled FreeType leaves unhinted component offsets unrounded");
        const FreeType::GuestGlyphSlotRec& slot = *face->glyph;
        Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING) == 0 && HasPoints(slot, RoundedComponentPoints) && HasRoundedMetrics(slot, vertBearingY),
                "FT_Load_Glyph rounds unhinted component offsets as FreeType 2.4.11 does");
        Require(loadedBitmaps.loadChar(face, code, FT_LOAD_NO_HINTING | FT_LOAD_RENDER) == 0 && slot.format == FT_GLYPH_FORMAT_BITMAP &&
                    slot.bitmap.width == 9 && slot.bitmap.rows == 18 && slot.bitmap_left == -1 && slot.bitmap_top == 18 && HasRoundedMetrics(slot, vertBearingY),
                "FT_Load_Char renders the rounded component outline");
        const FreeType::GuestMatrix matrix{0x10000, 0x4000, 0, 0x10000};
        const GuestVector delta{192, -64};
        loadedBitmaps.transform(face, &matrix, &delta);
        Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING) == 0 && HasPoints(slot, transformed) && HasRoundedMetrics(slot, vertBearingY) &&
                    ClearedBitmap(slot, 256),
                "the transform applies to the rounded component outline");
        Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING | FT_LOAD_IGNORE_TRANSFORM) == 0 && HasPoints(slot, RoundedComponentPoints),
                "FT_LOAD_IGNORE_TRANSFORM keeps the rounded component outline untransformed");
        loadedBitmaps.transform(face, nullptr, nullptr);
        Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release component offset faces");
        Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release component offset libraries");
    }
}

void TrickyComponentOffsets() {
    const std::vector<unsigned char> bytes = RoundedComponentFont(false, {{"name", TrickyName()}});
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize tricky component libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && FT_IS_TRICKY(oracle),
            "open tricky component faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size tricky component faces");
    Require(FT_Load_Glyph(oracle, 2, FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT) == 0 && oracle->glyph->outline.n_points == 8 &&
                oracle->glyph->outline.points[4].x == 130 && oracle->glyph->outline.points[4].y == 311,
            "bundled FreeType leaves the component offsets of an unhinted tricky face unrounded");
    const FreeType::GuestGlyphSlotRec& slot = *face->glyph;
    Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT) == 0 && HasPoints(slot, RoundedComponentPoints) &&
                HasRoundedMetrics(slot, 13),
            "FT_LOAD_NO_AUTOHINT rounds the component offsets of an unhinted tricky face as FreeType 2.4.11 does");
    Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING) == 0 && HasPoints(slot, RoundedComponentPoints) && HasRoundedMetrics(slot, 13),
            "a tricky face hinted despite FT_LOAD_NO_HINTING keeps its rounded components in place");
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release tricky component faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release tricky component libraries");
}

void TrickyVerticalComponentOffsets() {
    const std::vector<unsigned char> bytes = RoundedComponentFont(true, {{"name", TrickyName()}}, true);
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize tricky vertical component libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && FT_IS_TRICKY(oracle),
            "open tricky vertical component faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size tricky vertical component faces");
    Require(FT_Load_Glyph(oracle, 2, FT_LOAD_NO_SCALE) == 0 && oracle->glyph->metrics.vertBearingY + oracle->glyph->metrics.horiBearingY == 1024 &&
                FT_Load_Glyph(oracle, 2, FT_LOAD_NO_SCALE | FT_LOAD_NO_AUTOHINT) == 0 &&
                oracle->glyph->metrics.vertBearingY + oracle->glyph->metrics.horiBearingY == 1040,
            "bundled FreeType rounds the top phantom point of an instructed tricky composite only when it hints the unscaled load");
    Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT) == 0 && HasPoints(*face->glyph, RoundedComponentPoints) &&
                HasRoundedMetrics(*face->glyph, 73),
            "an unhinted tricky face takes its vertical bearing from the unrounded top phantom point as FreeType 2.4.11 does");
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release tricky vertical component faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release tricky vertical component libraries");
}

void TrickyBytecodeComponentOffsets() {
    const std::vector<unsigned char> bytes = RoundedComponentFont(false, {{"name", TrickyName()}, {"fpgm", FontFixture::Words({0x2800})}});
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize tricky bytecode component libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0 && FT_IS_TRICKY(oracle),
            "open tricky bytecode component faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size tricky bytecode component faces");
    Require(FT_Load_Glyph(oracle, 1, FT_LOAD_NO_RECURSE) == FT_Err_Invalid_Opcode && FT_Load_Glyph(oracle, 2, FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT) == 0 &&
                oracle->glyph->outline.n_points == 8 && oracle->glyph->outline.points[4].x == 130 && oracle->glyph->outline.points[4].y == 311,
            "bundled FreeType fails hinted loads of a tricky face whose font program fails and loads it unhinted");
    Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING | FT_LOAD_NO_AUTOHINT) == 0 && HasPoints(*face->glyph, RoundedComponentPoints) &&
                HasRoundedMetrics(*face->glyph, 13),
            "the component walk of an unhinted tricky face does not run its font program");
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release tricky bytecode component faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release tricky bytecode component libraries");
}

void ColorLayerComponents() {
    const std::vector<unsigned char> bytes = RoundedComponentFont(false, {{"COLR", FontFixture::Words({0, 1, 0, 14, 0, 20, 1, 2, 0, 1, 1, 0})},
                                                                         {"CPAL", FontFixture::Words({0, 1, 1, 1, 0, 14, 0, 0x0000, 0xFFFF})}});
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize color layer libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
            "open color layer faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size color layer faces");
    const FreeType::GuestMatrix matrix{0x10000, 0x4000, 0, 0x10000};
    const GuestVector delta{192, -64};
    FT_Matrix nativeMatrix{0x10000, 0x4000, 0, 0x10000};
    FT_Vector nativeDelta{192, -64};
    loadedBitmaps.transform(face, &matrix, &delta);
    FT_Set_Transform(oracle, &nativeMatrix, &nativeDelta);
    constexpr std::int32_t flags = FT_LOAD_NO_HINTING | FT_LOAD_COLOR | FT_LOAD_RENDER;
    Require(FT_Load_Glyph(oracle, 2, flags) == 0 && oracle->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA, "bundled FreeType renders the color layers of a COLR glyph");
    Require(loadedBitmaps.loadGlyph(face, 2, flags) == 0 && SameBitmap(*face->glyph, oracle->glyph),
            "the color layers of a COLR glyph keep the bundled load and the face transform");
    loadedBitmaps.transform(face, nullptr, nullptr);
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release color layer faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release color layer libraries");
}

void ComponentBudget() {
    const std::vector<unsigned char> bytes = DeepComponentFont();
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize component budget libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
            "open component budget faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size component budget faces");
    Require(FT_Load_Glyph(oracle, 32, FT_LOAD_NO_HINTING) == FT_Err_Array_Too_Large, "bundled FreeType rejects a component tree beyond the outline point limit");
    Require(loadedBitmaps.loadGlyph(face, 32, FT_LOAD_NO_HINTING) == FT_Err_Array_Too_Large,
            "a component tree beyond the outline point limit stops the walk and keeps the bundled error");
#ifndef ANYPS5_ENABLE_ASAN
    Require(FT_Load_Glyph(oracle, 34, FT_LOAD_NO_HINTING) == 0 && loadedBitmaps.loadGlyph(face, 34, FT_LOAD_NO_HINTING) == 0 &&
                SameLoadedGlyph(*face->glyph, oracle->glyph) && SamePoints(*face->glyph, oracle->glyph->outline),
            "a component tree beyond the record budget keeps the bundled outline");
#endif
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release component budget faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release component budget libraries");
}

void ComponentRecordBudget() {
    const std::vector<unsigned char> bytes = WideComponentFont();
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    FreeType::GuestFaceRec* face = nullptr;
    FT_Face oracle = nullptr;
    Require(forwarded.init(&library) == 0 && FT_Init_FreeType(&native) == 0, "initialize component record libraries");
    Require(forwarded.newMemoryFace(library, bytes.data(), static_cast<std::int64_t>(bytes.size()), 0, &face) == 0 && face && face->glyph &&
                FT_New_Memory_Face(native, bytes.data(), static_cast<FT_Long>(bytes.size()), 0, &oracle) == 0,
            "open component record faces");
    Require(loadedBitmaps.pixelSizes(face, 0, 18) == 0 && FT_Set_Pixel_Sizes(oracle, 0, 18) == 0, "size component record faces");
    Require(FT_Load_Glyph(oracle, 2, FT_LOAD_NO_RECURSE) == 0 && oracle->glyph->num_subglyphs == 10000 &&
                FT_Load_Glyph(oracle, 2, FT_LOAD_NO_HINTING) == FT_Err_Invalid_Composite,
            "bundled FreeType rejects a composite of 10000 components that lists itself first");
    Require(loadedBitmaps.loadGlyph(face, 2, FT_LOAD_NO_HINTING) == FT_Err_Invalid_Composite,
            "a component list beyond the record budget stops the walk and keeps the bundled error");
    Require(forwarded.doneFace(face) == 0 && FT_Done_Face(oracle) == 0, "release component record faces");
    Require(forwarded.finish(library) == 0 && FT_Done_FreeType(native) == 0, "release component record libraries");
}

void CharVariantIsDefault(decltype(&FT_Face_GetCharVariantIsDefault_nid_postfix) query) {
    auto cmap = FontFixture::Words({0, 2, 3, 1, 0, 20, 0, 5, 0, 52,
        4, 32, 0, 4, 4, 1, 0, 'A', 0xFFFF, 0, 'A', 0xFFFF, 1 - 'A', 1, 0, 0});
    constexpr std::array<unsigned char, 49> format14{
        0, 14, 0, 0, 0, 49, 0, 0, 0, 2,
        0, 0xFE, 0x0F, 0, 0, 0, 32, 0, 0, 0, 0,
        0x0E, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 40,
        0, 0, 0, 1, 0, 0, 'A', 0,
        0, 0, 0, 1, 0, 0, 'A', 0, 2
    };
    cmap.insert(cmap.end(), format14.begin(), format14.end());
    const auto bytes = FontFixture::BuildFont(3, {{"cmap", cmap}});
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FreeType::GuestFaceRec* guest = nullptr;
    FT_Library nativeLibrary = nullptr;
    FT_Face native = nullptr;
    Require(forwarded.init(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init selector libraries");
    Require(forwarded.newMemoryFace(guestLibrary, bytes.data(), bytes.size(), 0, &guest) == 0, "open guest format 14 face");
    Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), bytes.size(), 0, &native) == 0, "open native format 14 face");
    Require(query(nullptr, 'A', 0xFE0F) == -1, "missing selector face");
    const auto* selected = guest->charmap;
    struct Case {
        std::uint64_t character;
        std::uint64_t selector;
        int status;
    };
    constexpr Case cases[]{{'A', 0xFE0F, 1}, {'A', 0xE0100, 0}, {'B', 0xFE0F, -1}, {'A', 0xE0101, -1},
                           {0x100000041ull, 0x1000E0100ull, 0}};
    for (const auto& test : cases) {
        const auto expected = FT_Face_GetCharVariantIsDefault(native, static_cast<std::uint32_t>(test.character),
                                                             static_cast<std::uint32_t>(test.selector));
        Require(expected == test.status && query(guest, test.character, test.selector) == expected, "format 14 default selector status");
    }
    Require(guest->charmap == selected, "preserve selected Unicode charmap");
    Require(forwarded.doneFace(guest) == 0 && FT_Done_Face(native) == 0, "release selector faces");
    Require(forwarded.finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release selector libraries");
}

void Strokers() {
    FreeType::GuestLibrary* library = nullptr;
    FT_Library native = nullptr;
    Require(strokers.init(&library) == 0 && library && FT_Init_FreeType(&native) == 0, "initialize FreeType");
    std::vector<GuestVector> points{{0, 0}, {640, 0}, {640, 640}, {320, 960}, {0, 640}, {100, 100}, {300, 100}, {200, 300}};
    std::vector<FT_Vector> nativePoints;
    for (const GuestVector& point : points) nativePoints.push_back({static_cast<FT_Pos>(point.x), static_cast<FT_Pos>(point.y)});
    std::vector<unsigned char> tags{1, 1, 1, 0, 1, 1, 1, 1};
    std::vector<std::uint16_t> contours{4, 7};
    for (const std::uint8_t opened : {std::uint8_t{0}, std::uint8_t{1}}) {
        void* guest = nullptr;
        FT_Stroker host = nullptr;
        Require(strokers.create(library, &guest) == 0 && FT_Stroker_New(native, &host) == 0, "create strokers");
        strokers.set(guest, 48, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_MITER, 0x20000);
        FT_Stroker_Set(host, 48, FT_STROKER_LINECAP_ROUND, FT_STROKER_LINEJOIN_MITER, 0x20000);
        GuestOutline outline{2, 8, points.data(), tags.data(), contours.data(), 0};
        FT_Outline nativeOutline{2, 8, nativePoints.data(), tags.data(), contours.data(), 0};
        Require(strokers.parse(guest, &outline, opened) == FT_Stroker_ParseOutline(host, &nativeOutline, opened), "parse outline");
        Require(strokers.parse(guest, nullptr, opened) == FT_Err_Invalid_Argument, "parse null outline");
        Require(strokers.parse(guest, &outline, opened) == FT_Stroker_ParseOutline(host, &nativeOutline, opened), "parse outline again");
        for (const std::int32_t border : {FT_STROKER_BORDER_LEFT, FT_STROKER_BORDER_RIGHT}) {
            std::uint32_t pointCount = 0, contourCount = 0;
            FT_UInt nativePointCount = 0, nativeContourCount = 0;
            Require(strokers.borderCounts(guest, border, &pointCount, &contourCount) ==
                    FT_Stroker_GetBorderCounts(host, static_cast<FT_StrokerBorder>(border), &nativePointCount, &nativeContourCount), "border counts");
            Require(pointCount == nativePointCount && contourCount == nativeContourCount, "border count values");
            Require(border == FT_STROKER_BORDER_RIGHT || pointCount > 0, "left border has points");
            std::vector<GuestVector> exportedPoints(pointCount);
            std::vector<unsigned char> exportedTags(pointCount);
            std::vector<std::uint16_t> exportedContours(contourCount);
            GuestOutline exported{0, 0, exportedPoints.data(), exportedTags.data(), exportedContours.data(), 0};
            std::vector<FT_Vector> expectedPoints(pointCount);
            std::vector<unsigned char> expectedTags(pointCount);
            std::vector<unsigned short> expectedContours(contourCount);
            FT_Outline expected{0, 0, expectedPoints.data(), expectedTags.data(), expectedContours.data(), 0};
            strokers.exportBorder(guest, border, &exported);
            FT_Stroker_ExportBorder(host, static_cast<FT_StrokerBorder>(border), &expected);
            Require(exported.n_points == expected.n_points && exported.n_contours == expected.n_contours && exported.n_points == pointCount, "exported counts");
            for (std::uint32_t index = 0; index < pointCount; ++index) {
                Require(exportedPoints[index].x == expectedPoints[index].x && exportedPoints[index].y == expectedPoints[index].y, "exported points");
                Require(exportedTags[index] == expectedTags[index], "exported tags");
            }
            for (std::uint32_t index = 0; index < contourCount; ++index) Require(exportedContours[index] == expectedContours[index], "exported contours");
        }
        strokers.done(guest);
        FT_Stroker_Done(host);
    }
    FT_Done_FreeType(native);
    Require(strokers.finish(library) == 0, "release guest library");
}

template<class Function>
void Resolve(Function& function, void* library, bool patched, const char* nid, const char* name) {
    const char* symbol = patched ? nid : name;
#ifdef _WIN32
    function = reinterpret_cast<Function>(GetProcAddress(static_cast<HMODULE>(library), symbol));
#else
    function = reinterpret_cast<Function>(dlsym(library, symbol));
#endif
    if (!function) std::fprintf(stderr, "libSceFreeTypeOt: missing %s\n", symbol);
    Require(function != nullptr, "missing export");
}

void ValidatorInitialization(decltype(&ft_validator_init_nid_postfix) initialize) {
    struct Validator {
        const std::uint8_t* base;
        const std::uint8_t* limit;
        std::int32_t level;
        std::int32_t error;
        std::array<std::uint8_t, 96> jumpBuffer;
    };
    const std::array<std::uint8_t, 8> table{1, 2, 3, 4, 5, 6, 7, 8};
    Validator validator{};
    validator.jumpBuffer.fill(0xA5);
    const auto originalJumpBuffer = validator.jumpBuffer;
    for (const std::int32_t level : {0, 1, 2, -1}) {
        validator.error = 0x08;
        initialize(&validator, table.data(), table.data() + table.size(), level);
        Require(validator.base == table.data() && validator.limit == table.data() + table.size(), "validator table bounds");
        Require(validator.level == level && validator.error == 0, "validator level and cleared error");
        Require(validator.jumpBuffer == originalJumpBuffer, "validator jump buffer left alone");
    }
    initialize(&validator, nullptr, nullptr, 0);
    Require(validator.base == nullptr && validator.limit == nullptr && validator.level == 0 && validator.error == 0,
            "validator stores null bounds");
    Require(validator.jumpBuffer == originalJumpBuffer, "reinitialization preserves jump buffer");
    for (auto* bad : {static_cast<void*>(nullptr), reinterpret_cast<void*>(1)}) {
        bool faulted = false;
        try {
            initialize(bad, table.data(), table.data() + table.size(), 0);
        } catch (const std::exception& error) {
            faulted = IsGuestFault(error);
        }
        Require(faulted, "validator init faults on an inaccessible destination");
    }
}

}

static void SfntTables(void* library, void* dependency, bool patched) {
    decltype(&FT_Get_Sfnt_Table_nid_postfix) query = nullptr;
#ifdef _WIN32
    Resolve(query, library, patched, "omDz0x8lyHk", "FT_Get_Sfnt_TableForward_nid_no_patch");
#else
    Resolve(query, library, patched, "omDz0x8lyHk", "FT_Get_Sfnt_Table_nid_postfix");
#endif
    Require(query(nullptr, FT_SFNT_HEAD) == nullptr, "SFNT query without a face");
    decltype(&FT_Init_FreeType_nid_postfix) initialize = nullptr;
    decltype(&FT_Done_FreeType_nid_postfix) finish = nullptr;
    decltype(&FT_New_Memory_Face_nid_postfix) open = nullptr;
    decltype(&FT_Reference_Face_nid_postfix) retain = nullptr;
    decltype(&FT_Done_Face_nid_postfix) release = nullptr;
    Resolve(initialize, dependency, patched, "GNsiLzm4SH8", "FT_Init_FreeType_nid_postfix");
    Resolve(finish, dependency, patched, "dH02CpEEcYk", "FT_Done_FreeType_nid_postfix");
    Resolve(open, dependency, patched, "40Wa2neSLM0", "FT_New_Memory_Face_nid_postfix");
    Resolve(retain, dependency, patched, "HkSJXCHCQCU", "FT_Reference_Face_nid_postfix");
    Resolve(release, dependency, patched, "OgFczHko0w8", "FT_Done_Face_nid_postfix");

    const auto firstFont = FontFixture::BuildFont(3, {});
    const auto secondFont = FontFixture::BuildFont(4, {});
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FreeType::GuestFaceRec* first = nullptr;
    FreeType::GuestFaceRec* second = nullptr;
    FT_Library nativeLibrary = nullptr;
    FT_Face native = nullptr;
    Require(initialize(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init SFNT libraries");
    Require(open(guestLibrary, firstFont.data(), firstFont.size(), 0, &first) == 0, "open first guest SFNT face");
    Require(open(guestLibrary, secondFont.data(), secondFont.size(), 0, &second) == 0, "open second guest SFNT face");
    Require(FT_New_Memory_Face(nativeLibrary, firstFont.data(), firstFont.size(), 0, &native) == 0, "open native SFNT face");
    for (int tag = FT_SFNT_HEAD; tag <= FT_SFNT_MAX; ++tag) {
        const void* result = query(first, tag);
        const void* expected = FT_Get_Sfnt_Table(native, static_cast<FT_Sfnt_Tag>(tag));
        Require((result != nullptr) == (expected != nullptr), "SFNT table availability");
        Require(query(first, tag) == result, "stable SFNT pointer on repeated lookup");
    }
    const auto* firstMaxp = static_cast<const FreeType::GuestTtMaxProfile*>(query(first, FT_SFNT_MAXP));
    const auto* secondMaxp = static_cast<const FreeType::GuestTtMaxProfile*>(query(second, FT_SFNT_MAXP));
    const auto* expected = static_cast<const TT_MaxProfile*>(FT_Get_Sfnt_Table(native, FT_SFNT_MAXP));
    Require(firstMaxp && secondMaxp && expected && firstMaxp != secondMaxp, "distinct SFNT storage for each face");
    Require(firstMaxp->version == expected->version && firstMaxp->numGlyphs == expected->numGlyphs && secondMaxp->numGlyphs == 4,
            "SFNT maximum profiles");
    Require(FT_Reference_Face(native) == 0 && FT_Done_Face(native) == 0, "drop one native face reference");
    Require(FT_Get_Sfnt_Table(native, FT_SFNT_MAXP) == expected, "native SFNT pointer lives with retained face");
    Require(retain(first) == 0 && release(first) == 0, "drop one face reference");
    Require(firstMaxp->numGlyphs == expected->numGlyphs && query(first, FT_SFNT_MAXP) == firstMaxp, "SFNT pointer lives with retained face");
    Require(release(first) == 0, "release first SFNT face");
    Require(secondMaxp->numGlyphs == 4 && query(second, FT_SFNT_MAXP) == secondMaxp, "second SFNT face keeps its table");
    Require(release(second) == 0 && FT_Done_Face(native) == 0, "release remaining SFNT faces");
    Require(finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release SFNT libraries");
}

int main(int argc, char** argv) {
    Require(argc == 3, "expected library and export mode");
    const bool patched = std::strcmp(argv[2], "patched") == 0;
#ifdef _WIN32
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    void* library = LoadLibraryW(ArgumentPath(argv, 1).c_str());
#else
    void* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) std::fprintf(stderr, "%s\n", dlerror());
#endif
    Require(library != nullptr, "load requested library");
    decltype(&ft_validator_init_nid_postfix) initializeValidator = nullptr;
    Resolve(initializeValidator, library, patched, "2WLueaP8Qyc", "ft_validator_init_nid_postfix");
    ValidatorInitialization(initializeValidator);
    Resolve(ot.outlineBitmap, library, patched, "4RRjK-Wd1lU", "sceFreeTypeOtOutlineGetBitmap_nid_no_patch");
    Require(ot.outlineBitmap(nullptr, nullptr, nullptr) == FT_Outline_Get_Bitmap(nullptr, nullptr, nullptr),
            "outline bitmap without library");
#ifdef _WIN32
    const bool forwards = patched;
    void* dependency = GetModuleHandleA("libSceFreeType.prx");
#else
    const bool forwards = true;
    void* dependency = library;
#endif
    Require(dependency != nullptr, "locate libSceFreeType");
    void* faceProvider = forwards ? library : dependency;
    Resolve(forwarded.init, faceProvider, patched, "GNsiLzm4SH8", "FT_Init_FreeType_nid_postfix");
    Resolve(forwarded.finish, faceProvider, patched, "dH02CpEEcYk", "FT_Done_FreeType_nid_postfix");
    Resolve(forwarded.newMemoryFace, faceProvider, patched, "40Wa2neSLM0", "FT_New_Memory_Face_nid_postfix");
    Resolve(forwarded.doneFace, faceProvider, patched, "OgFczHko0w8", "FT_Done_Face_nid_postfix");
    Resolve(ot.setRenderer, library, patched, "Yu9oXRVmTTo", "sceFreeTypeOtSetRenderer_nid_no_patch");
    Require(ot.setRenderer(nullptr, nullptr, 0, nullptr) == FT_Set_Renderer(nullptr, nullptr, 0, nullptr),
            "reject a missing library");
#ifdef _WIN32
    Resolve(forwarded.validateClassicKern, library, patched, "pO0sA7m+UKY", "FT_ClassicKern_ValidateForward_nid_no_patch");
    Resolve(forwarded.freeClassicKern, library, patched, "exDiYq9Q1GM", "FT_ClassicKern_FreeForward_nid_no_patch");
#else
    Resolve(forwarded.validateClassicKern, library, patched, "pO0sA7m+UKY", "FT_ClassicKern_Validate_nid_postfix");
    Resolve(forwarded.freeClassicKern, library, patched, "exDiYq9Q1GM", "FT_ClassicKern_Free_nid_postfix");
#endif
    Require(forwarded.validateClassicKern(nullptr, 0, nullptr) == FT_ClassicKern_Validate(nullptr, 0, nullptr), "a classic kern validation of a missing face was not rejected like the host");
    forwarded.freeClassicKern(nullptr, nullptr);
#ifdef _WIN32
    Resolve(forwarded.validateTrueTypeGx, library, patched, "4+SScYDT5Pg", "FT_TrueTypeGX_ValidateForward_nid_no_patch");
    Resolve(forwarded.freeTrueTypeGx, library, patched, "4xG87W9dTSg", "FT_TrueTypeGX_FreeForward_nid_no_patch");
    Resolve(forwarded.validateOpenType, library, patched, "g8eLxL9VAhU", "FT_OpenType_ValidateForward_nid_no_patch");
    Resolve(forwarded.freeOpenType, library, patched, "C-PpdS5zris", "FT_OpenType_FreeForward_nid_no_patch");
#else
    Resolve(forwarded.validateTrueTypeGx, library, patched, "4+SScYDT5Pg", "FT_TrueTypeGX_Validate_nid_postfix");
    Resolve(forwarded.freeTrueTypeGx, library, patched, "4xG87W9dTSg", "FT_TrueTypeGX_Free_nid_postfix");
    Resolve(forwarded.validateOpenType, library, patched, "g8eLxL9VAhU", "FT_OpenType_Validate_nid_postfix");
    Resolve(forwarded.freeOpenType, library, patched, "C-PpdS5zris", "FT_OpenType_Free_nid_postfix");
#endif
    Require(forwarded.validateTrueTypeGx(nullptr, 0, nullptr, 0) == FT_TrueTypeGX_Validate(nullptr, 0, nullptr, 0), "a TrueTypeGX validation of a missing face was not rejected like the host");
    forwarded.freeTrueTypeGx(nullptr, nullptr);
    Require(forwarded.validateOpenType(nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr) == FT_OpenType_Validate(nullptr, 0, nullptr, nullptr, nullptr, nullptr, nullptr),
            "an OpenType validation of a missing face was not rejected like the host");
    forwarded.freeOpenType(nullptr, nullptr);
#ifdef _WIN32
    void* guestLibc = GetModuleHandleA("libc.prx");
#else
    void* guestLibc = library;
#endif
    Require(guestLibc != nullptr, "locate the guest libc");
    Resolve(FreeTypeOtValidatorSetjmpTarget, guestLibc, patched, "gNQ1V2vfXDE", "setjmp_nid_postfix");
    decltype(&ft_validator_error_nid_postfix) validatorError = nullptr;
    Resolve(validatorError, library, patched, "CfkNVHnT78w", "ft_validator_error_nid_postfix");
    ValidatorErrors(validatorError);
    ValidatorErrorStoresBeforeFault(validatorError);
    if (forwards) {
        Resolve(forwarded.init, library, patched, "GNsiLzm4SH8", "sceFreeTypeOtInitFreeType_nid_no_patch");
        Resolve(forwarded.addDefaultModules, library, patched, "pSgOzwkzx4Y", "sceFreeTypeOtAddDefaultModules_nid_no_patch");
        Resolve(forwarded.version, library, patched, "5qqbXOGlHw4", "sceFreeTypeOtLibraryVersion_nid_no_patch");
        Resolve(forwarded.pixelSizes, library, patched, "lJxMIwj81SQ", "FT_Set_Pixel_Sizes_nid_postfix");
        Resolve(forwarded.requestSize, library, patched, "PaDk9bdmdhU", "FT_Request_Size_nid_postfix");
        Resolve(forwarded.load, library, patched, "M156RuYoUbU", "FT_Load_Glyph_nid_postfix");
        Resolve(forwarded.hasGlyphNames, library, patched, "x8y0qzLiYOU", "FT_Has_PS_Glyph_Names_nid_postfix");
        Resolve(forwarded.getGlyph, dependency, patched, "eMKHL+Cj50k", "FT_Get_Glyph_nid_postfix");
        Resolve(forwarded.copyGlyph, library, patched, "Dr3F3qrSQ2c", "FT_Glyph_Copy_nid_postfix");
        Resolve(forwarded.doneGlyph, dependency, patched, "RdrrejUMiJ0", "FT_Done_Glyph_nid_postfix");
        Resolve(forwarded.outlineNew, library, patched, "QH2emcgeFck", "FT_Outline_New_nid_postfix");
        Resolve(forwarded.outlineDone, library, patched, "BqGJsJcFYaM", "FT_Outline_Done_nid_postfix");
        Resolve(forwarded.render, library, patched, "9km02mPqPJE", "FT_Outline_Render_nid_postfix");
        Resolve(forwarded.propertyGet, library, patched, "8fAMdZCnewA", "FT_Property_Get_nid_postfix");
        Resolve(forwarded.propertySet, library, patched, "LsB538+IPrE", "FT_Property_Set_nid_postfix");
        Resolve(forwarded.qalloc, library, patched, "hz-J3hohXW8", "FT_QAlloc_nid_postfix");
        Resolve(forwarded.realloc, library, patched, "HVSaZbxYi2s", "FT_Realloc_nid_postfix");
        Resolve(forwarded.qrealloc, library, patched, "KVbmKCGGowg", "FT_QRealloc_nid_postfix");
        Resolve(forwarded.getModule, dependency, patched, "swrIPzOxcmM", "FT_Get_Module_nid_postfix");
        Resolve(forwarded.removeModule, library, patched, "5ipBcLYVc2k", "FT_Remove_Module_nid_postfix");
        Resolve(forwarded.open, library, patched, "OeNH41MA2Vs", "sceFreeTypeOtOpenFace_nid_no_patch");
        Resolve(forwarded.newFace, library, patched, "j-uMQE+unFY", "sceFreeTypeOtNewFace_nid_no_patch");
        Resolve(forwarded.newMemoryFace, library, patched, "40Wa2neSLM0", "sceFreeTypeOtNewMemoryFace_nid_no_patch");
        Resolve(forwarded.oblique, library, patched, "wBKAYO7yEXw", "FT_GlyphSlot_Oblique_nid_postfix");
        Resolve(forwarded.embolden, library, patched, "73vg+nRH68g", "sceFreeTypeOtGlyphSlotEmbolden_nid_no_patch");
        Resolve(forwarded.renderGlyph, library, patched, "TCRmigbq7lc", "FT_Render_Glyph_nid_postfix");
        Libraries();
        Reallocations();
        Glyphs();
        ClassicInterpreter();
        decltype(&FT_Load_Glyph_nid_postfix) loadGlyph = nullptr;
        Resolve(loadGlyph, library, patched, "M156RuYoUbU", "sceFreeTypeOtLoadGlyph_nid_no_patch");
        decltype(&FT_Load_Char_nid_postfix) loadChar = nullptr;
        Resolve(loadChar, library, patched, "wPQ0rMK4-JU", "sceFreeTypeOtLoadChar_nid_no_patch");
        AutohintSelection(loadGlyph, loadChar);
        ClassicKern();
        TrueTypeGxValidation();
        OpenTypeValidation();
        Synthesis();
        LineMetrics();
        Emboldening();
    }
    AttachMetrics(library, dependency, patched);
    Resolve(variations.mmBlend, library, patched, "zetC8Tp1S8w", "sceFreeTypeOtSetMMBlendCoordinates_nid_no_patch");
    Resolve(variations.mmDesign, library, patched, "DAmwG6U7YIc", "sceFreeTypeOtSetMMDesignCoordinates_nid_no_patch");
    Resolve(variations.varBlend, library, patched, "ihIHD8BTNxI", "sceFreeTypeOtSetVarBlendCoordinates_nid_no_patch");
    Resolve(variations.varDesign, library, patched, "yCEJIsjIOO8", "sceFreeTypeOtSetVarDesignCoordinates_nid_no_patch");
    for (auto setter : {variations.mmBlend, variations.mmDesign, variations.varBlend, variations.varDesign})
        Require(setter(nullptr, 0, nullptr) == FT_Err_Invalid_Face_Handle, "reject missing variation face");
    if (forwards) Variations();
    if (forwards) {
        Resolve(sizeExports.pixelSizes, library, patched, "lJxMIwj81SQ", "sceFreeTypeOtSetPixelSizes_nid_no_patch");
        Resolve(sizeExports.charSize, library, patched, "xuY99Qcb108", "sceFreeTypeOtSetCharSize_nid_no_patch");
        Resolve(sizeExports.requestSize, library, patched, "PaDk9bdmdhU", "sceFreeTypeOtRequestSize_nid_no_patch");
        Resolve(sizeExports.activateSize, library, patched, "EBvr2CZnjVo", "FT_Activate_Size_nid_postfix");
        TrueTypeSizes();
        decltype(&FT_Get_Advance_nid_postfix) getAdvance = nullptr;
        decltype(&FT_Get_Advances_nid_postfix) getAdvances = nullptr;
        Resolve(getAdvance, library, patched, "dMSDtQsYuJM", "sceFreeTypeOtGetAdvance_nid_no_patch");
        Resolve(getAdvances, library, patched, "l55oKq6zmrA", "sceFreeTypeOtGetAdvances_nid_no_patch");
        VerticalAdvances(getAdvance, getAdvances);
    }
    TrackKerningExports track{};
#ifdef _WIN32
    constexpr const char* trackSymbol = "FT_Get_Track_KerningForward_nid_no_patch";
#else
    constexpr const char* trackSymbol = "FT_Get_Track_Kerning_nid_postfix";
#endif
    Require(dependency != nullptr, "locate the guest FreeType dependency for track kerning");
    Resolve(track.query, library, patched, "e2KoMPOAdZg", trackSymbol);
    Resolve(track.init, dependency, patched, "GNsiLzm4SH8", "FT_Init_FreeType_nid_postfix");
    Resolve(track.finish, dependency, patched, "dH02CpEEcYk", "FT_Done_FreeType_nid_postfix");
    Resolve(track.newMemoryFace, dependency, patched, "40Wa2neSLM0", "FT_New_Memory_Face_nid_postfix");
    Resolve(track.doneFace, dependency, patched, "OgFczHko0w8", "FT_Done_Face_nid_postfix");
    TrackKerning(track);
    Resolve(ot.sin, library, patched, "L1uHkWTazkI", "sceFreeTypeOtSin_nid_no_patch");
    Resolve(ot.tan, library, patched, "dojyaLKzKN0", "sceFreeTypeOtTan_nid_no_patch");
    Resolve(ot.vectorUnit, library, patched, "3WpTQrvGUcU", "sceFreeTypeOtVectorUnit_nid_no_patch");
    decltype(&FT_Face_GetCharVariantIndex_nid_postfix) charVariantIndex = nullptr;
#ifdef _WIN32
    Resolve(charVariantIndex, library, patched, "dPcZ76eZb64", "FT_Face_GetCharVariantIndexForward_nid_no_patch");
#else
    Resolve(charVariantIndex, library, patched, "dPcZ76eZb64", "FT_Face_GetCharVariantIndex_nid_postfix");
#endif
    CharVariantIndex(charVariantIndex);
    Resolve(ot.orientation, library, patched, "weVsBCT+TTQ", "sceFreeTypeOtOutlineGetOrientation_nid_no_patch");
    Resolve(ot.copy, library, patched, "Bhm8Injl0KA", "FT_Outline_Copy_nid_postfix");
    decltype(&FT_Get_Multi_Master_nid_postfix) multiMaster = nullptr;
#ifdef _WIN32
    Resolve(multiMaster, library, patched, "pORpGtdlfqQ", "FT_Get_Multi_MasterForward_nid_no_patch");
#else
    Resolve(multiMaster, library, patched, "pORpGtdlfqQ", "FT_Get_Multi_Master_nid_postfix");
#endif
    MultiMaster(multiMaster);
    decltype(&FT_Face_GetCharsOfVariant_nid_postfix) getCharsOfVariant = nullptr;
    decltype(&FT_Face_GetVariantSelectors_nid_postfix) getVariantSelectors = nullptr;
    decltype(&FT_Face_GetVariantsOfChar_nid_postfix) getVariantsOfChar = nullptr;
#ifdef _WIN32
    Resolve(getCharsOfVariant, library, patched, "tl72PmqhXww", "FT_Face_GetCharsOfVariantForward_nid_no_patch");
    Resolve(getVariantSelectors, library, patched, "9Lm2mfsSmws", "FT_Face_GetVariantSelectorsForward_nid_no_patch");
    Resolve(getVariantsOfChar, library, patched, "mGMeRKWGTL4", "FT_Face_GetVariantsOfCharForward_nid_no_patch");
#else
    Resolve(getCharsOfVariant, library, patched, "tl72PmqhXww", "FT_Face_GetCharsOfVariant_nid_postfix");
    Resolve(getVariantSelectors, library, patched, "9Lm2mfsSmws", "FT_Face_GetVariantSelectors_nid_postfix");
    Resolve(getVariantsOfChar, library, patched, "mGMeRKWGTL4", "FT_Face_GetVariantsOfChar_nid_postfix");
#endif
    VariantSelectors(getCharsOfVariant, getVariantSelectors, getVariantsOfChar);
    decltype(&FT_Get_Font_Format_nid_postfix) fontFormat = nullptr;
#ifdef _WIN32
    Resolve(fontFormat, library, patched, "N1S26TrBLLk", "FT_Get_Font_FormatForward_nid_no_patch");
#else
    Resolve(fontFormat, library, patched, "N1S26TrBLLk", "FT_Get_Font_Format_nid_postfix");
#endif
    FontFormat(fontFormat);
    decltype(&FT_Get_PFR_Advance_nid_postfix) pfrAdvance = nullptr;
    decltype(&FT_Get_PFR_Kerning_nid_postfix) pfrKerning = nullptr;
    decltype(&FT_Get_PFR_Metrics_nid_postfix) pfrMetrics = nullptr;
    Resolve(pfrAdvance, library, patched, "NVuvsPgTXto", "FT_Get_PFR_AdvanceForward_nid_no_patch");
    Resolve(pfrKerning, library, patched, "qBohKqdkAqE", "FT_Get_PFR_KerningForward_nid_no_patch");
    Resolve(pfrMetrics, library, patched, "OqaxEkRhr+8", "FT_Get_PFR_MetricsForward_nid_no_patch");
    PfrQueries(pfrAdvance, pfrKerning, pfrMetrics);
    Resolve(ot.decompose, library, patched, "++lgV9pRsO4", "FT_Outline_Decompose_nid_postfix");
    decltype(&FT_Face_GetCharVariantIsDefault_nid_postfix) charVariantIsDefault = nullptr;
#ifdef _WIN32
    Resolve(charVariantIsDefault, library, patched, "Vrab2WK1mgk", "FT_Face_GetCharVariantIsDefaultForward_nid_no_patch");
#else
    Resolve(charVariantIsDefault, library, patched, "Vrab2WK1mgk", "FT_Face_GetCharVariantIsDefault_nid_postfix");
#endif
    CharVariantIsDefault(charVariantIsDefault);
    Resolve(loadedBitmaps.pixelSizes, faceProvider, patched, "lJxMIwj81SQ", "FT_Set_Pixel_Sizes_nid_postfix");
    Resolve(loadedBitmaps.loadGlyph, library, patched, "M156RuYoUbU", "sceFreeTypeOtLoadGlyph_nid_no_patch");
    Resolve(loadedBitmaps.loadChar, library, patched, "wPQ0rMK4-JU", "sceFreeTypeOtLoadChar_nid_no_patch");
    Resolve(loadedBitmaps.render, faceProvider, patched, "TCRmigbq7lc", "FT_Render_Glyph_nid_postfix");
    Resolve(loadedBitmaps.transform, faceProvider, patched, "bcM5xfX2SeA", "FT_Set_Transform_nid_postfix");
    LoadedBitmaps();
    ComponentOffsets();
    TrickyComponentOffsets();
    TrickyVerticalComponentOffsets();
    TrickyBytecodeComponentOffsets();
    ColorLayerComponents();
    ComponentBudget();
    ComponentRecordBudget();
    if (forwards) {
        Resolve(strokers.init, library, patched, "GNsiLzm4SH8", "FT_Init_FreeType_nid_postfix");
        Resolve(strokers.finish, library, patched, "dH02CpEEcYk", "FT_Done_FreeType_nid_postfix");
        Resolve(strokers.create, library, patched, "eqGCaeizvWM", "sceFreeTypeOtStrokerNew_nid_no_patch");
        Resolve(strokers.done, library, patched, "+RLa-6fbshA", "sceFreeTypeOtStrokerDone_nid_no_patch");
        Resolve(strokers.set, library, patched, "B3uU5aDZn94", "sceFreeTypeOtStrokerSet_nid_no_patch");
        Resolve(strokers.parse, library, patched, "RvFx7dv9ThU", "sceFreeTypeOtStrokerParseOutline_nid_no_patch");
        Resolve(strokers.borderCounts, library, patched, "LfyUi-LkdCk", "sceFreeTypeOtStrokerGetBorderCounts_nid_no_patch");
        Resolve(strokers.exportBorder, library, patched, "7cIS2cFG3PE", "sceFreeTypeOtStrokerExportBorder_nid_no_patch");
    }
    SfntTables(library, dependency, patched);
    Trigonometry();
    Outlines();
    if (forwards) Strokers();
    decltype(&ft_validator_run_nid_postfix) runValidator = nullptr;
    Resolve(runValidator, library, patched, "5DQUuOYK190", "ft_validator_run_nid_postfix");
    ValidatorRun(runValidator);
    std::puts("libSceFreeTypeOt: trigonometry, outline helpers and forwarded exports match FreeType");
    return 0;
}

namespace {

void AttachMetrics(void* library, void* dependency, bool patched) {
    decltype(&FT_Attach_File_nid_postfix) attach = nullptr;
#ifdef _WIN32
    Resolve(attach, library, patched, "21vkVuOP2lk", "FT_Attach_FileForward_nid_no_patch");
#else
    Resolve(attach, library, patched, "21vkVuOP2lk", "FT_Attach_File_nid_postfix");
#endif
    decltype(&FT_Init_FreeType_nid_postfix) initialize = nullptr;
    decltype(&FT_Done_FreeType_nid_postfix) finish = nullptr;
    decltype(&FT_New_Memory_Face_nid_postfix) open = nullptr;
    decltype(&FT_Done_Face_nid_postfix) release = nullptr;
    decltype(&FT_Get_Kerning_nid_postfix) kerning = nullptr;
    Resolve(initialize, dependency, patched, "GNsiLzm4SH8", "FT_Init_FreeType_nid_postfix");
    Resolve(finish, dependency, patched, "dH02CpEEcYk", "FT_Done_FreeType_nid_postfix");
    Resolve(open, dependency, patched, "40Wa2neSLM0", "FT_New_Memory_Face_nid_postfix");
    Resolve(release, dependency, patched, "OgFczHko0w8", "FT_Done_Face_nid_postfix");
    Resolve(kerning, dependency, patched, "LPtlB241JSg", "FT_Get_Kerning_nid_postfix");

    const auto& root = GuestAppRoot();
    const auto app0 = root / "app0";
    const auto path = app0 / "fixture.afm";
    {
        std::ofstream file(path, std::ios::binary);
        file << Type1Fixture::Afm();
        Require(static_cast<bool>(file), "write AFM fixture");
    }

    const auto bytes = Type1Fixture::Font();
    FreeType::GuestLibrary* guestLibrary = nullptr;
    FreeType::GuestFaceRec* guestFace = nullptr;
    FT_Library nativeLibrary = nullptr;
    FT_Face nativeFace = nullptr;
    Require(initialize(&guestLibrary) == 0 && FT_Init_FreeType(&nativeLibrary) == 0, "init attach libraries");
    Require(open(guestLibrary, bytes.data(), bytes.size(), 0, &guestFace) == 0, "open guest Type 1 face");
    Require(FT_New_Memory_Face(nativeLibrary, bytes.data(), bytes.size(), 0, &nativeFace) == 0, "open native Type 1 face");
    Require(!(guestFace->face_flags & FT_FACE_FLAG_KERNING) && !FT_HAS_KERNING(nativeFace), "Type 1 face starts without kerning");
    const auto previous = std::filesystem::current_path();
    std::filesystem::current_path(root);
    const int error = attach(guestFace, "/app0/fixture.afm");
    std::filesystem::current_path(previous);
    Require(error == 0 && FT_Attach_File(nativeFace, path.string().c_str()) == 0, "attach AFM to guest and native faces");
    Require(guestFace->face_flags == nativeFace->face_flags && FT_HAS_KERNING(nativeFace), "publish attached kerning flag");
    Require(std::filesystem::remove(path), "remove attached metrics file");

    const auto glyph = FT_Get_Char_Index(nativeFace, 'A');
    GuestVector actual{};
    FT_Vector expected{};
    Require(glyph != 0 && FT_Get_Kerning(nativeFace, glyph, glyph, FT_KERNING_UNSCALED, &expected) == 0, "read native attached kerning");
    Require(kerning(guestFace, glyph, glyph, FT_KERNING_UNSCALED, &actual) == 0 && actual.x == expected.x && actual.y == expected.y &&
                expected.x == -50, "read guest attached kerning after file removal");
    Require(release(guestFace) == 0 && FT_Done_Face(nativeFace) == 0, "release attach faces");
    Require(finish(guestLibrary) == 0 && FT_Done_FreeType(nativeLibrary) == 0, "release attach libraries");
    std::filesystem::remove(app0);
    std::filesystem::remove(root);
}

}
