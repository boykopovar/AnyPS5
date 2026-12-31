# libSceAgcDriver

## change [Stencil planes in guest memory]

- [Stencil planes in guest memory](../../../core/libs/prx/libSceAgcDriver/Graphics/src/DepthSurface.cpp) (libSceAgcDriver): the stencil plane of a single-sample surface with the 64 KiB Z swizzle is stored and reloaded as a whole plane, not in units. A draw that writes stencil and an HTILE stencil clear mark it drawn, a bind alone does not; a read that overlaps it stores it; a guest write collected when the surface is next bound or its stencil sampled reloads it unless a stencil clear is pending. A new surface starts from `DB_STENCIL_CLEAR`, not from guest memory, so a stencil test there does not see the guest's bytes, and a draw into a part of the plane stores the clear value over the rest. Its layout is taken to be the depth plane's swizzle at one byte per texel; that is not measured. PPSA05684 moves stencil between depth targets with buffer copies every frame.
