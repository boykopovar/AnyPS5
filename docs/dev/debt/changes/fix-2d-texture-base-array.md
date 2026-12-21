# libSceAgcDriver

## add Functional

- [BASE_ARRAY of 1D and 2D T#s, HEIGHT and DEPTH of 1D T#s](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) (libSceAgcDriver) - ignored, as RDNA2 does (gfx1036, [hardware oracle](../HW_ORACLE.md)), not measured on the PS5's gfx1013: over a linear 64x4 32_UINT image of three slices, `image_load` through a 2D T# (DIM 2D and 2D array) and a 1D T# (DIM 1D), and `image_store` through both, address slice 0 at `BASE_ARRAY` 1 on 256 of 256 lanes; a 1D T# with `HEIGHT` 4 and `DEPTH` 2 reads row 0 of slice 0. On a 2D MSAA T#, an FMASK T# and a PS4 T# these fields still throw: unmeasured. Closes when: those are measured.
