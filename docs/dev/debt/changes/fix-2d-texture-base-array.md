# libSceAgcDriver

## add Functional

- [BASE_ARRAY of 1D and 2D T#s, HEIGHT and DEPTH of 1D T#s](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) (libSceAgcDriver) - ignored, as RDNA2 does (gfx1036, [hardware oracle](../HW_ORACLE.md)), not measured on the PS5's gfx1013: over a linear 64x4 32_UINT image of three slices, `image_load` through a 2D T# (DIM 2D and 2D array) and a 1D T# (DIM 1D), and `image_store` through both, address slice 0 at `BASE_ARRAY` 1 on 256 of 256 lanes; a 1D T# with `HEIGHT` 4 and `DEPTH` 2 reads row 0 of slice 0. On a 2D MSAA T#, an FMASK T# and a PS4 T# these fields still throw: unmeasured. Closes when: those are measured.

## change [Linear 2D texture pitch]

- [Linear 2D texture pitch](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) (libSceAgcDriver) - the PS5's gfx1013 is not measured, and a `DEPTH` pitch on a block-compressed or mipmapped linear 2D T# throws; from a PS4 guest, a base-array one and any pitch other than the default throw too. A single-level uncompressed linear 2D T# uses `DEPTH` + 1 as its row pitch in elements, raised to the width and rounded up to 256 bytes, as `image_load` read it on RDNA2 (gfx1036, AMD Windows driver 32.0.21030.31, [hardware oracle](../HW_ORACLE.md)) in 135 kernels over 8_UINT, 16_UINT, 32_UINT and 32_32_UINT, widths 16 to 300 and pitches of 1 to 2048 elements.
