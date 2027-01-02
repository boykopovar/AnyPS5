#include "prx/libcairo/include/GlyphDrawing.hpp"
#include "prx/libc/include/General.hpp"

#include <CairoBackend.h>

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <vector>

static_assert(sizeof(CairoGlyph) == 24);
static_assert(offsetof(CairoGlyph, x) == 8);
static_assert(offsetof(CairoGlyph, y) == 16);

namespace {

cairo_t* Backend(CairoContext* context) {
    return reinterpret_cast<cairo_t*>(context);
}

template<typename Draw>
void WithGlyphs(const char* function, CairoContext* context, const CairoGlyph* glyphs, int numGlyphs, Draw draw) {
    if constexpr (sizeof(unsigned long) == sizeof(std::uint64_t)) {
        static_cast<void>(function);
        static_assert(sizeof(cairo_glyph_t) == sizeof(CairoGlyph));
        static_assert(offsetof(cairo_glyph_t, x) == offsetof(CairoGlyph, x));
        static_assert(offsetof(cairo_glyph_t, y) == offsetof(CairoGlyph, y));
        draw(reinterpret_cast<const cairo_glyph_t*>(glyphs), numGlyphs);
    } else {
        if (aps5_cairo_status(Backend(context)) != CAIRO_STATUS_SUCCESS) return;
        if (!glyphs || numGlyphs <= 0) {
            draw(nullptr, numGlyphs);
            return;
        }
        const auto count = static_cast<std::size_t>(numGlyphs);
        std::vector<CairoGlyph> guestGlyphs(count);
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(guestGlyphs.data(), glyphs, count * sizeof(CairoGlyph));
        errno = savedErrno;
        if (!copied) GuestFault_nid_no_patch(function);
        std::vector<cairo_glyph_t> host(count);
        for (std::size_t i = 0; i < count; ++i) {
            host[i] = {static_cast<unsigned long>(guestGlyphs[i].index), guestGlyphs[i].x, guestGlyphs[i].y};
        }
        draw(host.data(), numGlyphs);
    }
}

}

extern "C" {

void APS5_VABI cairo_show_glyphs(CairoContext* context, const CairoGlyph* glyphs, int numGlyphs) {
    WithGlyphs(__func__, context, glyphs, numGlyphs, [context](const cairo_glyph_t* host, int count) {
        aps5_cairo_show_glyphs(Backend(context), host, count);
    });
}

void APS5_VABI cairo_glyph_path(CairoContext* context, const CairoGlyph* glyphs, int numGlyphs) {
    WithGlyphs(__func__, context, glyphs, numGlyphs, [context](const cairo_glyph_t* host, int count) {
        aps5_cairo_glyph_path(Backend(context), host, count);
    });
}

}
