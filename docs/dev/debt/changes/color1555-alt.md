# libSceAgcDriver

## change [1_5_5_5 color targets]

- [1_5_5_5 color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) render into A1R5G5B5: X bits 0-4, Y 5-9, Z 10-14, W 15 ([fpPS4](https://github.com/red-prig/fpPS4) `kSurfaceFormat1_5_5_5`; packed 16-bit textures entry). STD, ALT, STD_REV, ALT_REV fill XYZW with RGBA, BGRA, ABGR, ARGB ([Mesa 26.2.2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/amd/common/ac_formats.c) `ac_translate_colorswap`); shadPS4 and KytyPS5 (which names it 5_5_5_1) swap red and blue. Host tests cover tiled and linear texels, DCC clears, and red-and-alpha masked blending under ALT; the export direction and which field each blend constant reaches are not measured on a PS5. UNORM only. Throw: blending other than a copy with STD_REV or ALT_REV, which keep alpha in X; unclamped blending, whose merge would read the R16_UINT view as float; resolves between swaps. PPSA06699 renders into it.
