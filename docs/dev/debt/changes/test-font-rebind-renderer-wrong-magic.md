# libSceFont

## change [sceFontRebindRenderer]

- [sceFontRebindRenderer](../../../core/libs/prx/libSceFont/src/Open.cpp): follows the shadPS4 port. A PS5 payload process (firmware 11.60) returned `0x80460005` for a null handle and for a zeroed 256-byte block, which is `SCE_FONT_ERROR_INVALID_FONT_HANDLE` here; the other return codes are unmeasured: `SCE_FONT_ERROR_NOT_BOUND_RENDERER` for a font without a renderer, `SCE_FONT_ERROR_FATAL` for a renderer with a wrong magic, and `SCE_FONT_OK` on a bound font, repeated calls included. The `guest_font_rebind_renderer` test pins the invalid handle, unbound, bound and wrong-magic cases.
