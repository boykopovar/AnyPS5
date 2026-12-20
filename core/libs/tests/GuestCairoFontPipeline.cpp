#include "prx/libcairo/libcairo.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "CairoFontPipelineReference.hpp"

#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace Reference = CairoFontPipelineReference;

void Check(bool condition, const char* reason) {
    if (!condition) {
        std::fprintf(stderr, "cairo font pipeline: %s\n", reason);
        std::abort();
    }
}

constexpr CairoMatrix matrix{18, 1.5, 2, 14, 0, 0};
constexpr CairoMatrix ctm{1.25, 0, 0, 0.75, 0, 0};
constexpr std::array<int, 4> values{CAIRO_ANTIALIAS_GRAY, CAIRO_SUBPIXEL_ORDER_BGR,
    CAIRO_HINT_STYLE_SLIGHT, CAIRO_HINT_METRICS_OFF};

cairo_font_options_t* Options() {
    auto* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, static_cast<cairo_antialias_t>(values[0]));
    cairo_font_options_set_subpixel_order(options, static_cast<cairo_subpixel_order_t>(values[1]));
    cairo_font_options_set_hint_style(options, static_cast<cairo_hint_style_t>(values[2]));
    cairo_font_options_set_hint_metrics(options, static_cast<cairo_hint_metrics_t>(values[3]));
    return options;
}

using Font = std::unique_ptr<CairoScaledFont, decltype(&cairo_scaled_font_destroy)>;

Font Create(const CairoMatrix& fontMatrix = matrix, const CairoMatrix& transform = ctm) {
    auto* surface = cairo_image_surface_create(0, 96, 64);
    auto* context = cairo_create(surface);
    cairo_select_font_face(context, "sans", 0, 0);
    auto* face = Reference::Face(context);
    auto* options = Options();
    Font font(cairo_scaled_font_create(face, &fontMatrix, &transform, options), cairo_scaled_font_destroy);
    cairo_font_options_destroy(options);
    cairo_destroy(context);
    cairo_surface_destroy(surface);
    return font;
}

template<class F>
void Rejects(F function) {
    errno = EDOM;
    bool threw = false;
    try { function(); } catch (const std::runtime_error&) { threw = true; }
    Check(threw && errno == EDOM, "invalid guest memory throws and preserves errno");
}

template<class F>
void Faults(F function, const char* message = "a null scaled font is a guest fault") {
    bool faulted = false;
    try {
        function();
    } catch (const std::runtime_error& error) {
        faulted = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
    }
    Check(faulted, message);
}

void NullScaledFont() {
    Faults([] { cairo_scaled_font_get_font_face(nullptr); });
    CairoTextExtents extents{1, 2, 3, 4, 5, 6};
    Faults([&] { cairo_scaled_font_glyph_extents(nullptr, nullptr, 0, &extents); });
    Check(extents.x_bearing == 0 && extents.y_bearing == 0 && extents.width == 0 && extents.height == 0 &&
        extents.x_advance == 0 && extents.y_advance == 0, "a null scaled font zeroes the extents before it faults");
    CairoGlyph* glyphs = nullptr;
    int glyphCount = 0;
    Faults([&] { cairo_scaled_font_text_to_glyphs(nullptr, 0, 0, "A", -1, &glyphs, &glyphCount,
        nullptr, nullptr, nullptr); });
    auto* options = cairo_font_options_create();
    Faults([&] { cairo_scaled_font_get_font_options(nullptr, options); });
    cairo_font_options_destroy(options);
}

void Creation() {
    auto font = Create();
    Check(cairo_scaled_font_status(font.get()) == 0, "created font succeeds");
    Check(Reference::Options(font.get()) == values, "constructor preserves every public font option");
    auto* copied = cairo_font_options_create();
    cairo_scaled_font_get_font_options(font.get(), copied);
    auto* face = cairo_scaled_font_get_font_face(font.get());
    Check(face != nullptr, "font face is borrowed from scaled font");
    Font roundtrip(cairo_scaled_font_create(face, &matrix, &ctm, copied), cairo_scaled_font_destroy);
    Check(Reference::Options(roundtrip.get()) == values, "queried options reconstruct the font");
    cairo_font_options_destroy(copied);
    cairo_scaled_font_get_font_options(font.get(), nullptr);
    auto* nil = cairo_font_options_copy(nullptr);
    cairo_scaled_font_get_font_options(font.get(), nil);
    Font failed(cairo_scaled_font_create(face, &matrix, &ctm, nil), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(failed.get()) == 1, "nil font options produce no-memory font");
    const CairoMatrix zero{};
    Font nullCtmBeforeOptions(cairo_scaled_font_create(face, &zero, nullptr, nil), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullCtmBeforeOptions.get()) == 7,
        "a zero font matrix is valid and null ctm precedes failed options");
    cairo_font_options_destroy(nil);
    Font nullOptions(cairo_scaled_font_create(face, &matrix, &ctm, nullptr), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullOptions.get()) == 7, "null options produce null-pointer font");
    CairoMatrix invalid = matrix;
    invalid.xx = std::numeric_limits<double>::infinity();
    auto bad = Create(invalid);
    Check(cairo_scaled_font_status(bad.get()) == 5, "nonfinite matrix produces invalid-matrix font");
    auto* defaults = Options();
    cairo_scaled_font_get_font_options(bad.get(), defaults);
    Check(cairo_font_options_get_antialias(defaults) == CAIRO_ANTIALIAS_DEFAULT,
        "failed font query resets options to defaults");
    cairo_font_options_destroy(defaults);
    auto degenerate = Create(zero);
    Check(cairo_scaled_font_status(degenerate.get()) == 0, "zero font matrix remains valid");
    auto* options = Options();
    Font nullFace(cairo_scaled_font_create(nullptr, &matrix, &ctm, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullFace.get()) == 7, "null face produces null-pointer font");
    Font nullMatrix(cairo_scaled_font_create(face, nullptr, &ctm, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullMatrix.get()) == 7, "null font matrix produces null-pointer font");
    Font nullCtm(cairo_scaled_font_create(face, &matrix, nullptr, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullCtm.get()) == 7, "null ctm produces null-pointer font");
    CairoMatrix undefined = matrix;
    undefined.xx = std::numeric_limits<double>::quiet_NaN();
    Font nullFaceBeforeMatrix(cairo_scaled_font_create(nullptr, &undefined, &ctm, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullFaceBeforeMatrix.get()) == 7, "null face precedes an invalid font matrix");
    Font nullMatrixBeforeCtm(cairo_scaled_font_create(face, nullptr, &undefined, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullMatrixBeforeCtm.get()) == 7, "null font matrix precedes an invalid ctm");
    Font invalidBeforeNull(cairo_scaled_font_create(face, &undefined, nullptr, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(invalidBeforeNull.get()) == 5, "font matrix is validated before ctm");
    Font faceBeforeNull(cairo_scaled_font_create(cairo_scaled_font_get_font_face(bad.get()), nullptr, nullptr,
        options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(faceBeforeNull.get()) == 1, "face status precedes null arguments");
    const auto* unreadable = reinterpret_cast<const CairoMatrix*>(1);
    Font faceBeforeUnreadable(cairo_scaled_font_create(cairo_scaled_font_get_font_face(bad.get()), unreadable,
        unreadable, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(faceBeforeUnreadable.get()) == 1, "face status precedes unreadable matrices");
    const auto notImplemented = NotImplementedCalls_nid_no_patch();
    Faults([&] { cairo_scaled_font_create(face, unreadable, &ctm, options); });
    Faults([&] { cairo_scaled_font_create(face, &matrix, unreadable, options); });
    Font invalidBeforeUnreadable(cairo_scaled_font_create(face, &undefined, unreadable, options),
        cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(invalidBeforeUnreadable.get()) == 5, "font matrix is validated before ctm is read");
    Font nullBeforeUnreadable(cairo_scaled_font_create(face, nullptr, unreadable, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(nullBeforeUnreadable.get()) == 7, "null font matrix precedes an unreadable ctm");
    Check(NotImplementedCalls_nid_no_patch() == notImplemented, "unreadable matrices are guest faults");
    cairo_font_options_destroy(options);
}

void Conversion(const char* text, int length, int glyphCapacity, int clusterCapacity, bool withClusters) {
    const auto expected = Reference::Convert(matrix, ctm, values, text, length, glyphCapacity, clusterCapacity, withClusters);
    auto font = Create();
    std::vector<CairoGlyph> storage(glyphCapacity > 0 ? glyphCapacity : 1);
    std::vector<CairoTextCluster> clusterStorage(clusterCapacity > 0 ? clusterCapacity : 1);
    auto* originalGlyphs = glyphCapacity == 0 ? nullptr : storage.data();
    auto* originalClusters = clusterCapacity == 0 ? nullptr : clusterStorage.data();
    auto* glyphs = originalGlyphs;
    auto* clusters = originalClusters;
    int glyphCount = glyphCapacity, clusterCount = clusterCapacity, flags = 99;
    errno = EDOM;
    const int status = cairo_scaled_font_text_to_glyphs(font.get(), 3.25, 21.5, text, length,
        &glyphs, &glyphCount, withClusters ? &clusters : nullptr, &clusterCount, &flags);
    Check(errno == EDOM, "conversion preserves errno");
    Check(status == expected.status && glyphCount == expected.glyphCount && flags == expected.flags,
        "conversion status, count and flags match native");
    if (withClusters) Check(clusterCount == expected.clusterCount, "cluster count matches native");
    Check((glyphs != originalGlyphs) == expected.glyphsReplaced, "glyph storage reuse matches native");
    if (withClusters) Check((clusters != originalClusters) == expected.clustersReplaced, "cluster storage reuse matches native");
    if (status == 0) {
        for (int i = 0; i < glyphCount; ++i) {
            const auto& want = expected.glyphs[static_cast<std::size_t>(i)];
            Check(glyphs[i].index == want.index && glyphs[i].x == want.x && glyphs[i].y == want.y,
                "glyph indices and positions match native");
        }
        if (withClusters) for (int i = 0; i < clusterCount; ++i) {
            const auto& want = expected.clusters[static_cast<std::size_t>(i)];
            Check(clusters[i].numBytes == want.numBytes && clusters[i].numGlyphs == want.numGlyphs,
                "UTF-8 cluster mapping matches native");
        }
        CairoTextExtents extents{};
        cairo_scaled_font_glyph_extents(font.get(), glyphs, glyphCount, &extents);
        const auto want = Reference::Extents(matrix, ctm, values, expected.glyphs);
        Check(std::bit_cast<std::array<double, 6>>(extents) == std::bit_cast<std::array<double, 6>>(want),
            "glyph extents match native");
        auto* surface = cairo_image_surface_create(0, 96, 64);
        auto* context = cairo_create(surface);
        cairo_set_scaled_font(context, font.get());
        Check(Reference::ContextStatus(context) == 0, "created scaled font attaches to guest context");
        cairo_show_glyphs(context, glyphs, glyphCount);
        Check(Reference::ContextStatus(context) == 0, "produced glyphs draw on guest surface");
        cairo_destroy(context);
        cairo_surface_destroy(surface);
    }
    if (glyphs != originalGlyphs) cairo_glyph_free(glyphs);
    if (withClusters && clusters != originalClusters) std::free(clusters);
}

void Conversions() {
    for (bool clusters : {false, true}) {
        for (int capacity : {0, 1, 64}) {
            Conversion("A gW", -1, capacity, capacity, clusters);
            Conversion("\xc3\xa9 \xe4\xb8\xad", -1, capacity, capacity, clusters);
            Conversion("", -1, capacity, capacity, clusters);
            Conversion(nullptr, -1, capacity, capacity, clusters);
            Conversion("A\0B", 3, capacity, capacity, clusters);
            Conversion("A gW", 2, capacity, capacity, clusters);
            Conversion("\xc0\xaf", 2, capacity, capacity, clusters);
            Conversion("\xe2\x82", 2, capacity, capacity, clusters);
            Conversion("text", -2, capacity, capacity, clusters);
        }
        Conversion("A gW", -1, 0, 64, clusters);
        Conversion("A gW", -1, 64, 0, clusters);
        Conversion("text", -1, -1, 0, clusters);
        Conversion("text", -1, 0, -1, clusters);
    }
}

int finalized;

void FlushScaledFonts() {
    Reference::FlushScaledFonts();
    auto* surface = cairo_image_surface_create(0, 8, 8);
    auto* context = cairo_create(surface);
    cairo_select_font_face(context, "monospace", 1, 1);
    auto* face = Reference::Face(context);
    auto* options = cairo_font_options_create();
    const CairoMatrix identity{1, 0, 0, 1, 0, 0};
    for (int i = 0; i < 300; ++i) {
        const CairoMatrix scale{1.0 + i, 0, 0, 1.0 + i, 0, 0};
        cairo_scaled_font_destroy(cairo_scaled_font_create(face, &scale, &identity, options));
    }
    cairo_font_options_destroy(options);
    cairo_destroy(context);
    cairo_surface_destroy(surface);
    Reference::FlushScaledFonts();
}

void APS5_VABI Finalized(void* data) {
    finalized += *static_cast<int*>(data);
}

CairoFontFace* finalizingFace;
CairoFontFace* referencedWhileFinalizing;

void APS5_VABI ReferenceWhileFinalizing(void* data) {
    Finalized(data);
    referencedWhileFinalizing = cairo_font_face_reference(finalizingFace);
}

void Faces() {
    int value = 3;
    CairoUserDataKey key{};
    auto* surface = cairo_image_surface_create(0, 96, 64);
    auto* context = cairo_create(surface);
    cairo_select_font_face(context, "serif", 0, 0);
    auto* face = Reference::Face(context);
    Check(Reference::Face(context) == face, "native face keeps one guest handle");
    auto* options = Options();
    Font font(cairo_scaled_font_create(face, &matrix, &ctm, options), cairo_scaled_font_destroy);
    Check(cairo_scaled_font_status(font.get()) == 0, "guest handle creates a scaled font");
    Check(cairo_scaled_font_get_font_face(font.get()) == face, "scaled font returns the face it was created with");
    const auto references = Reference::FaceReferences(font.get());
    Check(cairo_font_face_reference(face) == face, "reference returns the guest handle");
    Check(Reference::FaceReferences(font.get()) == references + 1, "reference reaches the native face");
    Check(cairo_font_face_set_user_data(face, &key, &value, Finalized) == 0, "native-backed face stores user data");
    Check(cairo_font_face_get_user_data(face, &key) == &value, "native-backed face returns user data");
    cairo_destroy(context);
    cairo_surface_destroy(surface);
    font.reset();
    FlushScaledFonts();
    Check(finalized == 0, "guest reference keeps the native face alive");
    cairo_font_face_destroy(face);
    FlushScaledFonts();
    Check(finalized == 3, "last native release finalizes the guest handle");

    auto bad = Create(CairoMatrix{std::numeric_limits<double>::infinity(), 0, 0, 1, 0, 0});
    auto* nil = cairo_scaled_font_get_font_face(bad.get());
    Check(nil == cairo_scaled_font_get_font_face(bad.get()), "static native face keeps one guest handle");
    Check(cairo_font_face_reference(nil) == nil, "static native face ignores references");
    cairo_font_face_destroy(nil);
    Check(cairo_font_face_set_user_data(nil, &key, &value, Finalized) != 0, "static native face rejects user data");

    FreeType::GuestFaceRec record{};
    auto* unbacked = cairo_ft_font_face_create_for_ft_face(&record, 0);
    Rejects([&] { cairo_scaled_font_create(unbacked, &matrix, &ctm, options); });
    auto* drawSurface = cairo_image_surface_create(0, 96, 64);
    auto* drawContext = cairo_create(drawSurface);
    Rejects([&] { cairo_set_font_face(drawContext, unbacked); });
    cairo_destroy(drawContext);
    cairo_surface_destroy(drawSurface);
    cairo_font_face_destroy(unbacked);
    cairo_font_options_destroy(options);

    auto* finalSurface = cairo_image_surface_create(0, 96, 64);
    auto* finalContext = cairo_create(finalSurface);
    cairo_select_font_face(finalContext, "fantasy", 0, 0);
    finalizingFace = Reference::Face(finalContext);
    Check(cairo_font_face_set_user_data(finalizingFace, &key, &value, ReferenceWhileFinalizing) == 0,
        "native-backed face stores a finalizer");
    cairo_destroy(finalContext);
    cairo_surface_destroy(finalSurface);
    FlushScaledFonts();
    Check(finalized == 6, "last native release runs the finalizer");
    Check(referencedWhileFinalizing == finalizingFace, "a finalizer references its native-backed face as Cairo does");
}

void Contexts() {
    auto* surface = cairo_image_surface_create(0, 96, 64);
    auto* context = cairo_create(surface);
    auto font = Create();
    auto* face = cairo_scaled_font_get_font_face(font.get());
    cairo_select_font_face(context, "monospace", 1, 1);
    Check(Reference::Face(context) != face, "different starting font face");
    cairo_set_font_face(context, face);
    Check(Reference::Face(context) == face, "font face attachment preserves pointer");
    cairo_set_font_face(context, nullptr);
    Check(Reference::ContextStatus(context) == 0, "null face resets context font");
    cairo_scale(context, ctm.xx, ctm.yy);
    cairo_set_scaled_font(context, font.get());
    CairoMatrix usedMatrix{};
    cairo_scaled_font_get_font_matrix(Reference::ContextFont(context), &usedMatrix);
    Check(std::bit_cast<std::array<double, 6>>(usedMatrix) == std::bit_cast<std::array<double, 6>>(matrix),
        "context uses created font matrix");
    Check(Reference::Options(Reference::ContextFont(context)) == values, "context uses created font options");
    font.reset();
    cairo_show_text(context, "Alive");
    Check(Reference::ContextStatus(context) == 0, "context retains font after caller releases it");
    cairo_set_scaled_font(context, nullptr);
    Check(Reference::ContextStatus(context) == 7, "null scaled font sets sticky context error");
    cairo_destroy(context);
    cairo_surface_destroy(surface);
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteBytes = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteBytes) ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void HostWriteGuards(CairoScaledFont* font) {
    const ScopedHostWriteHook hostWriteHook;
    auto expectHostWrite = [](const void* address, std::size_t bytes) {
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(address);
        g_expectedHostWriteBytes = bytes;
        g_expectedHostWriteHits = 0;
    };

    auto* badExtents = reinterpret_cast<CairoTextExtents*>(1);
    expectHostWrite(badExtents, sizeof(CairoTextExtents));
    Faults([&] { cairo_scaled_font_glyph_extents(font, nullptr, 0, badExtents); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "glyph extents opens HostWrite for invalid extents");

    CairoTextExtents extents{};
    expectHostWrite(&extents, sizeof(CairoTextExtents));
    errno = EBUSY;
    cairo_scaled_font_glyph_extents(font, nullptr, 0, &extents);
    Check(g_expectedHostWriteHits >= 2 && errno == EBUSY,
        "glyph extents opens HostWrite and preserves errno");

    CairoGlyph* glyphs = nullptr;
    CairoTextCluster* clusters = nullptr;
    int glyphCount = 0;
    int clusterCount = 0;
    int flags = 0;
    auto* badInt = reinterpret_cast<int*>(1);
    auto* badGlyphs = reinterpret_cast<CairoGlyph**>(1);
    auto* badClusters = reinterpret_cast<CairoTextCluster**>(1);

    expectHostWrite(badInt, sizeof(int));
    Faults([&] { cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", -1,
        &glyphs, badInt, nullptr, nullptr, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "text_to_glyphs opens HostWrite for invalid numGlyphs");

    expectHostWrite(badInt, sizeof(int));
    Faults([&] { cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", -1,
        nullptr, &glyphCount, nullptr, badInt, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "text_to_glyphs opens HostWrite for invalid numClusters");

    expectHostWrite(badGlyphs, sizeof(CairoGlyph*));
    Faults([&] { cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", 1,
        badGlyphs, &glyphCount, nullptr, nullptr, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "text_to_glyphs opens HostWrite for invalid glyphs");

    expectHostWrite(badClusters, sizeof(CairoTextCluster*));
    Faults([&] { cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", 1,
        &glyphs, &glyphCount, badClusters, &clusterCount, &flags); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "text_to_glyphs opens HostWrite for invalid clusters");

    expectHostWrite(badInt, sizeof(int));
    Faults([&] { cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", 1,
        &glyphs, &glyphCount, &clusters, &clusterCount, badInt); }, "an unreadable or unwritable argument is a guest fault");
    Check(g_expectedHostWriteHits == 1, "text_to_glyphs opens HostWrite for invalid clusterFlags");

    CairoGlyph glyphStorage{};
    CairoTextCluster clusterStorage{};
    glyphs = &glyphStorage;
    clusters = &clusterStorage;
    glyphCount = 1;
    clusterCount = 1;
    expectHostWrite(&glyphCount, sizeof(int));
    errno = EBUSY;
    Check(cairo_scaled_font_text_to_glyphs(font, 0, 0, "A", 1,
        &glyphs, &glyphCount, &clusters, &clusterCount, &flags) == 0,
        "text_to_glyphs succeeds with HostWrite hook");
    Check(g_expectedHostWriteHits >= 2 && errno == EBUSY,
        "text_to_glyphs opens HostWrite and preserves errno");
}

void Errors() {
    NullScaledFont();
    auto font = Create();
    int glyphCount = 99, clusterCount = 99, flags = 99;
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, "A", -1, nullptr, &glyphCount,
        nullptr, &clusterCount, &flags) == 7, "missing glyph output reports null pointer");
    Check(glyphCount == 0 && clusterCount == 0 && flags == 99, "early argument errors reset counts only");
    CairoGlyph* glyphs = nullptr;
    CairoTextCluster* clusters = nullptr;
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, "A", -1, &glyphs, &glyphCount,
        &clusters, &clusterCount, nullptr) == 7, "cluster flags are mandatory with clusters");
    Check(cairo_scaled_font_status(font.get()) == 0, "argument errors do not poison font");
    Faults([&] { cairo_scaled_font_text_to_glyphs(font.get(), 0, 0,
        reinterpret_cast<const char*>(1), -1, &glyphs, &glyphCount, nullptr, nullptr, nullptr); }, "unreadable text is a guest fault");
    Faults([&] { cairo_scaled_font_text_to_glyphs(font.get(), 0, 0,
        "A", 1, reinterpret_cast<CairoGlyph**>(1), &glyphCount, nullptr, nullptr, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Faults([&] { cairo_scaled_font_text_to_glyphs(font.get(), 0, 0,
        "A", -1, nullptr, reinterpret_cast<int*>(1), nullptr, nullptr, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Faults([&] { cairo_scaled_font_text_to_glyphs(font.get(), 0, 0,
        "A", -1, &glyphs, reinterpret_cast<int*>(1), nullptr, nullptr, nullptr); }, "an unreadable or unwritable argument is a guest fault");
    Faults([&] { cairo_scaled_font_text_to_glyphs(font.get(), 0, 0,
        "A", -1, nullptr, &glyphCount, nullptr, reinterpret_cast<int*>(1), nullptr); }, "an unreadable or unwritable argument is a guest fault");
    glyphs = nullptr;
    glyphCount = 0;
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, "A", -1, &glyphs, &glyphCount,
        nullptr, reinterpret_cast<int*>(1), nullptr) == 0 && glyphCount == 1,
        "cluster count is ignored without clusters");
    cairo_glyph_free(glyphs);

    CairoGlyph glyphStorage{};
    CairoTextCluster clusterStorage{};
    glyphs = &glyphStorage;
    clusters = &clusterStorage;
    glyphCount = clusterCount = std::numeric_limits<int>::max();
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, "A", 1, &glyphs, &glyphCount,
        &clusters, &clusterCount, &flags) == 0, "large advertised capacities allow a small conversion");
    Check(glyphs == &glyphStorage && clusters == &clusterStorage && glyphCount == 1 && clusterCount == 1 &&
        clusterStorage.numBytes == 1 && clusterStorage.numGlyphs == 1, "large capacities reuse caller buffers");

    glyphs = nullptr;
    clusters = nullptr;
    glyphCount = clusterCount = -1;
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, "A", 1, &glyphs, &glyphCount,
        &clusters, &clusterCount, &flags) == 0 && glyphCount == 1 && clusterCount == 1,
        "counts are ignored when the caller provides no arrays");
    cairo_glyph_free(glyphs);
    std::free(clusters);

    const std::string longText((std::size_t{1} << 20) + 3, 'A');
    glyphs = nullptr;
    glyphCount = 0;
    Check(cairo_scaled_font_text_to_glyphs(font.get(), 0, 0, longText.c_str(), -1, &glyphs, &glyphCount,
        nullptr, nullptr, nullptr) == 0 && glyphCount == static_cast<int>(longText.size()),
        "terminated text longer than 1 MiB converts in full");
    cairo_glyph_free(glyphs);

    Faults([&] { cairo_scaled_font_glyph_extents(font.get(), reinterpret_cast<const CairoGlyph*>(1), 1,
        reinterpret_cast<CairoTextExtents*>(1)); }, "an unreadable or unwritable argument is a guest fault");
    auto failed = Create(CairoMatrix{std::numeric_limits<double>::infinity(), 0, 0, 1, 0, 0});
    glyphCount = 17;
    Check(cairo_scaled_font_text_to_glyphs(failed.get(), 0, 0, reinterpret_cast<const char*>(1), -1,
        nullptr, &glyphCount, nullptr, nullptr, nullptr) == 5 && glyphCount == 17,
        "failed font returns before inspecting guest arguments");
    CairoTextExtents empty{};
    cairo_scaled_font_glyph_extents(failed.get(), reinterpret_cast<const CairoGlyph*>(1), 1, &empty);
    Check(std::bit_cast<std::array<double, 6>>(empty) == std::array<double, 6>{},
        "failed font gives empty extents without reading glyphs");
    const std::vector<CairoGlyph> wide{{(std::uint64_t{1} << 32) + 'A', 0, 0}, {~std::uint64_t{0}, 7.5, 2}, {0x80000000f0000067ULL, 15, -1}};
    std::vector<CairoGlyph> lowBits = wide;
    for (auto& glyph : lowBits) glyph.index &= 0x0fffffff;
    CairoTextExtents wideExtents{}, lowBitExtents{};
    cairo_scaled_font_glyph_extents(font.get(), wide.data(), static_cast<int>(wide.size()), &wideExtents);
    cairo_scaled_font_glyph_extents(font.get(), lowBits.data(), static_cast<int>(lowBits.size()), &lowBitExtents);
    Check(std::bit_cast<std::array<double, 6>>(wideExtents) == std::bit_cast<std::array<double, 6>>(lowBitExtents) &&
        std::bit_cast<std::array<double, 6>>(lowBitExtents) == std::bit_cast<std::array<double, 6>>(Reference::Extents(matrix, ctm, values, lowBits)),
        "a glyph index is measured by its low 28 bits on every host");
    HostWriteGuards(font.get());
}

}

int main(int argc, char** argv) {
    Check(argc == 2, "test mode supplied");
    const std::string_view mode = argv[1];
    if (mode == "creation") Creation();
    else if (mode == "conversion") Conversions();
    else if (mode == "contexts") Contexts();
    else if (mode == "errors") Errors();
    else if (mode == "faces") Faces();
    else Check(false, "known test mode");
}
