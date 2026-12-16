# libSceAgcDriver

## add Functional

- [Texture levels past MAX_MIP](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestTextureResource.cpp) (libSceAgcDriver) - the PS5's gfx1013 is not measured: a single-level view past MAX_MIP reads the level at the surface's address, as RDNA2 (gfx1036, [hardware oracle](../HW_ORACLE.md)) does unless MAX_MIP is nonzero and the level belongs in a mip tail. Still throw: views of several such levels, level 15 (the GPU reads zero and drops stores), 3D, DCC and PS4 surfaces, a nonzero `DEPTH` on a 2D T#, a level whose row pitch or array slice size differs from its own one-level surface's, and a tail slot that would grow the surface. Closes when: these views are implemented and measured on a PS5. Labels: console.
