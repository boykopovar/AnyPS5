# libSceAgcDriver

## add Functional

- [Two and four channel component swaps](../../../core/libs/prx/libSceAgcDriver/Graphics/src/State.cpp) (libSceAgcDriver) - 8_8, 16_16 and 32_32 targets take all four `COMP_SWAP` values and 32_32_32_32 takes the four of 8_8_8_8, as in AMD PAL's `ColorCompSwap` and the CB_COLOR0_INFO register reference; none is measured on a console. Two channel targets store (R, G), (R, A), (G, R) and (A, R). `SWAP_STD_REV` blends like `SWAP_STD`, with the red and green blend constants exchanged. `SWAP_ALT_REV` keeps alpha in its first channel and blends only with one equation for color and alpha. Throws: a separate alpha blend, destination-alpha or constant color factors into `SWAP_ALT_REV`, unclamped normalized blending into `SWAP_STD_REV` or `SWAP_ALT_REV`, dual-source blending into either, and blending into `SWAP_STD_REV` or `SWAP_ALT_REV` 32_32_32_32 float targets. Closes when: measured on a PS5.
