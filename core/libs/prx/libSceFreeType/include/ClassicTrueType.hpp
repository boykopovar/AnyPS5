#ifndef CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_CLASSICTRUETYPE_HPP
#define CORE_LIBS_PRX_LIBSCEFREETYPE_INCLUDE_CLASSICTRUETYPE_HPP

#include <ft2build.h>
#include FT_FREETYPE_H

namespace FreeType {

[[gnu::visibility("hidden")]] bool RoundTrueTypeScale(FT_Face host);
[[gnu::visibility("hidden")]] bool RoundsComponentOffsets(FT_Face host, FT_Int32 flags);
[[gnu::visibility("hidden")]] FT_Error LoadRoundedComponents(FT_Face host, FT_UInt glyph, FT_Int32 flags);
[[gnu::visibility("hidden")]] void UseHorizontalHeaderMetrics(FT_Face host);

}

#endif
