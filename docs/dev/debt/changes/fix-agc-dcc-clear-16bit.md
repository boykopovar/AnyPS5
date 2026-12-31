# libSceAgcDriver

## change [5_6_5 color targets]

- [5_6_5 color targets](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - not measured on a PS5: the export direction, the blend constants and destination alpha (read as 1). `SWAP_ALT`, `SWAP_ALT_REV`, non-UNORM numbers and unclamped blending (its merge would read the R16_UINT view as float) throw. DCC codes 0001 and 1110 set alpha apart from color, which the format lacks and [Mesa 26.2.2](https://gitlab.freedesktop.org/mesa/mesa/-/blob/mesa-26.2.2/src/gallium/drivers/radeonsi/si_clear.c) never writes: a CB metadata pass or a multisampled DCC clear of them throws, a draw or sample uses the stored texels. 0000 and 1111 expand. X is bits 0-4, Y 5-10, Z 11-15; `SWAP_STD_REV` writes exports as they are and `SWAP_STD` exchanges X and Z. PPSA27305 uses `SWAP_STD_REV` (discussion #6434).
