# libSceFont

## add Unknown function info

- [sceFontRenderSurfaceSetScissor and sceFontRenderSurfaceSetStyleFrame](../../../core/libs/prx/libSceFont/src/Render.cpp) (libSceFont) - console behavior for page-straddling, unwritable, or wraparound `FontRenderSurface` and `FontStyleFrame` guest pointers is unverified; field addresses are validated with `offsetof` overflow checks and writability preflights before writing so rejected calls leave surface fields unchanged while preserving `errno`.
