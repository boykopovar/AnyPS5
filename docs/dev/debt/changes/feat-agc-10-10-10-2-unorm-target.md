# libSceAgcDriver

## add Functional

- [10_10_10_2 unorm color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - `CB_COLOR_INFO.FORMAT` 8 renders into R32_UINT attachments, because Vulkan has no format with the 2-bit field in the low bits; the pixel shader packs each export and uses `ROUND_MODE` to choose rounding or truncation. The field order (2, 10, 10, 10 bits from bit 0) and the four component swaps follow Mesa's [`ac_formats.c`](https://gitlab.freedesktop.org/mesa/mesa/-/blob/418c4cfa6708a0e0b1175e72fb8fd27d3ca1615a/src/amd/common/ac_formats.c) (`HAS_SIZE(2, 10, 10, 10)`, `ac_translate_colorswap`), not a console measurement. Blending, DCC and partial writes of a multisampled target throw (a blend that only replaces the stored color is drawn), and so does every number type but unorm. My First Gran Turismo (PPSA24156) binds this format.
